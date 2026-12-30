/// Runs the bytecode of a function on tickets. It is a table: for each operation what it takes, what it gives and when it throws. What stands in no table
/// refuses, and so does everything that would throw or that writes to something that was there. What the function makes itself it may write to: that exists only on paper. The functions of
/// scripts that it calls run here too, and what they look at stands in the plan of the outermost one. Nothing here knows the engine (wall.h).
#include "wall.h"
#include <stddef.h>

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
    EV_FOUR(PO_put_var_ref0, PO_put_var_ref)
    EV_FOUR(PO_set_var_ref0, PO_set_var_ref)
    EV_FOUR(PO_call0, PO_call)
#undef EV_FOUR
    if (op >= PO_push_minus1 && op <= PO_push_7)
        return EV_LONG(PO_push_i32, op - PO_push_0);
    switch (op) {
    case PO_push_i8: return EV_LONG(PO_push_i32, ev_read(rest, 1));
    case PO_push_i16: return EV_LONG(PO_push_i32, ev_read(rest, 2));
    case PO_push_const8: return EV_LONG(PO_push_const, rest[0]);
    case PO_fclosure8: return EV_LONG(PO_fclosure, rest[0]);
    case PO_get_loc8: return EV_LONG(PO_get_loc, rest[0]);
    case PO_put_loc8: return EV_LONG(PO_put_loc, rest[0]);
    case PO_set_loc8: return EV_LONG(PO_set_loc, rest[0]);
    case PO_inc_loc: case PO_dec_loc: case PO_add_loc: return EV_LONG(op, rest[0]);
    case PO_get_loc: case PO_put_loc: case PO_set_loc: case PO_get_arg: case PO_put_arg: case PO_set_arg: case PO_get_var_ref:
    case PO_get_loc_check: case PO_put_loc_check: case PO_set_loc_uninitialized: case PO_get_var_ref_check: case PO_array_from: case PO_object_from: case PO_rest:
    case PO_put_loc_check_init: case PO_close_loc: case PO_put_var_ref: case PO_set_var_ref: case PO_put_var_ref_check: case PO_put_var_ref_check_init:
    case PO_call: case PO_tail_call: case PO_call_method: case PO_tail_call_method: case PO_call_constructor: case PO_apply:
        return EV_LONG(op, ev_read(rest, 2) & 0xffff);
    case PO_copy_data_properties: case PO_special_object: case PO_for_of_next: return EV_LONG(op, rest[0]);
    case PO_push_i32: case PO_push_const: case PO_push_atom_value: case PO_get_field: case PO_get_field2: case PO_get_var: case PO_put_field: case PO_define_field: case PO_define_method: case PO_fclosure: return EV_LONG(op, ev_read(rest, 4));
    case PO_if_false8: return EV_LONG(PO_if_false, at + 1 + ev_read(rest, 1));
    case PO_if_true8: return EV_LONG(PO_if_true, at + 1 + ev_read(rest, 1));
    case PO_goto8: return EV_LONG(PO_goto, at + 1 + ev_read(rest, 1));
    case PO_goto16: return EV_LONG(PO_goto, at + 1 + ev_read(rest, 2));
    case PO_if_false: case PO_if_true: case PO_goto: return EV_LONG(op, at + 1 + ev_read(rest, 4));
    default: return plain;
    }
#undef EV_LONG
}

static P_SMALL PTicket ev_call(PDesk *d, PTicket function, PTicket this_value, PTicket new_target, int argc, const PTicket *argv);

/// Looks for a name in an object and in the prototypes above it. A getter is called for `receiver`.
static P_SMALL PTicket ev_find(PDesk *d, PTicket object, PName name, PTicket receiver)
{
    PTicket value;

    for (PTicket at = object; at != P_NO_TICKET; at = door_proto(d, at)) {
        door_step(d);
        door_pass(d, at);
        PFound found = door_own(d, at, name, &value);
        if (found == P_GETS)
            return ev_call(d, value, receiver, P_NO_TICKET, 0, &receiver);
        if (found == P_VALUE)
            return value;
    }
    return P_NO_TICKET;
}

/// `value.name`. Of a simple value only the length of a text is known here.
static P_SMALL PTicket ev_undefined(PDesk *d) { return door_simple(d, P_UNDEFINED, false); }
static P_SMALL PTicket ev_get(PDesk *d, PTicket of, PName name)
{
    PKind kind = door_kind(d, of);

    if (kind == P_STRING && name == door_word(d, P_WORD_LENGTH))
        return door_number(d, door_text_length(d, door_same(d, of)));
    PTicket value = ev_find(d, kind == P_OBJECT ? of : door_above_simple(d, kind, name), name, of);
    return value == P_NO_TICKET ? ev_undefined(d) : value;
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
        value = ev_find(d, door_globals(d, false), name, door_globals(d, false));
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
    PTicket test = ev_find(d, type, door_word(d, P_WORD_HAS_INSTANCE), type);
    if (test == P_NO_TICKET || door_code(d, test).engine != P_HAS_INSTANCE || (pass != P_SCRIPT && pass != P_ENGINE))
        door_refuse(d, P_WHY("instanceof in another way"));
    if (door_kind(d, value) != P_OBJECT)
        return false;
    PTicket wanted = ev_find(d, type, door_word(d, P_WORD_PROTOTYPE), type);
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

/// `object.name = value`. A name that a prototype has as well could mean something else there.
static P_SMALL void ev_set(PDesk *d, PTicket object, PName name, PTicket value)
{
    PTicket held, above;

    if (!door_is_made(d, object))
        door_refuse(d, P_WHY("a write to something that was there"));
    above = door_proto(d, object);
    if (door_own(d, object, name, &held) == P_NOT_THERE && above != P_NO_TICKET && ev_find(d, above, name, object) != P_NO_TICKET)
        door_refuse(d, P_WHY("a write over a prototype"));
    door_put(d, object, name, value);
}

/// `{ ...from }`, without the names that `without` has itself. `sets` as `Object.assign()` does it, which writes over prototypes and setters.
static P_SMALL void ev_copy(PDesk *d, PTicket to, PTicket from, PTicket without, bool sets)
{
    const PKind kind = door_kind(d, from);
    const bool leaves_out = door_kind(d, without) == P_OBJECT;
    PTicket value, held;
    PFound found;
    PName name;

    if (kind == P_STRING)
        door_refuse(d, P_WHY("a copy of a text"));
    for (int i = 0; kind == P_OBJECT && (found = door_next(d, from, i, &name, &value)) != P_NOT_THERE; i++) {
        door_step(d);
        if (!name || (leaves_out && door_own(d, without, name, &held) != P_NOT_THERE))
            continue;
        if (found == P_GETS)
            value = ev_call(d, value, from, P_NO_TICKET, 0, &from);
        if (sets)
            ev_set(d, to, name, value);
        else
            door_put(d, to, name, value);
    }
}

/// Asks that something is a list which has the usual prototype, and no `own` of its own.
static P_SMALL void ev_usual(PDesk *d, PTicket list, PWord own)
{
    PTicket held;

    if (door_kind(d, list) != P_OBJECT || door_pass(d, list) != P_LIST || door_proto(d, list) != door_usual(d, P_LIST) || door_own(d, list, door_word(d, own), &held) != P_NOT_THERE)
        door_refuse(d, P_WHY("no usual list"));
}
static P_SMALL PTicket ev_make(PDesk *d, PPass pass) { return door_make(d, pass, door_usual(d, pass)); }
/// The members of a set as a list. Nobody can change it meanwhile, because it was there before.
static P_SMALL PTicket ev_members(PDesk *d, PTicket set)
{
    const PTicket steps = door_usual(d, P_SET), list = ev_make(d, P_LIST);
    const PTicket walks = ev_find(d, set, door_word(d, P_WORD_ITERATOR), set), next = ev_find(d, steps, door_word(d, P_WORD_NEXT), steps);

    if (walks == P_NO_TICKET || door_code(d, walks).engine != P_WALKS_SET || next == P_NO_TICKET || door_code(d, next).engine != P_STEPS_OF_SET || ev_find(d, steps, door_word(d, P_WORD_RETURN), steps) != P_NO_TICKET)
        door_refuse(d, P_WHY("a set that is walked in another way"));
    const int count = door_members(d, set);
    for (int i = 0; i < count; i++)
        door_put(d, list, door_index(d, i), door_member(d, set, i));
    return list;
}
/// How many elements the list has that is walked, which takes the place of `over`. `which` says what each step gives.
static P_SMALL int ev_walk(PDesk *d, PTicket *over, PEngine *which)
{
    *which = P_WALKS_VALUES;
    if (door_kind(d, *over) == P_OBJECT && door_pass(d, *over) == P_SET)
        *over = ev_members(d, *over);
    if (door_is_made(d, *over) && door_pass(d, *over) == P_STEPS)
        *over = door_stepped(d, *over, which);
    else
        ev_usual(d, *over, P_WORD_ITERATOR);
    door_walks(d);
    return door_count(d, *over);
}
static P_SMALL PTicket ev_item(PDesk *d, PTicket list, int i)
{
    PTicket value;

    door_step(d);
    if (door_own(d, list, door_index(d, i), &value) != P_VALUE)
        door_refuse(d, P_WHY("a list with holes"));
    return value;
}
/// A list of `count` elements.
static P_SMALL PTicket ev_list(PDesk *d, int count, const PTicket *values)
{
    PTicket list = ev_make(d, P_LIST);

    for (int i = 0; i < count; i++)
        door_put(d, list, door_index(d, i), values[i]);
    return list;
}

static P_SMALL void ev_push(PDesk *d, PTicket list, PTicket value) { door_put(d, list, door_index(d, door_count(d, list)), value); }
/// What step `i` of a walk gives.
static P_SMALL PTicket ev_step(PDesk *d, PTicket list, int i, PEngine which)
{
    if (which == P_WALKS_VALUES)
        return ev_item(d, list, i);
    PTicket pair[2] = { door_number(d, i) };
    if (which == P_WALKS_KEYS)
        return pair[0];
    pair[1] = ev_item(d, list, i);
    return ev_list(d, 2, pair);
}

/// Operations that only move what lies on the stack. False if this is none.
static P_SMALL bool ev_moves(int op, PTicket **top)
{
    static const struct {
        uint8_t op, takes;
        char gives[7];
    } moves[] = { { PO_nip, 2, "1" }, { PO_nip1, 3, "12" }, { PO_dup, 1, "00" }, { PO_dup1, 2, "001" }, { PO_dup2, 2, "0101" }, { PO_dup3, 3, "012012" }, { PO_insert2, 2, "101" }, { PO_insert3, 3, "2012" },
        { PO_insert4, 4, "30123" }, { PO_perm3, 3, "102" }, { PO_perm4, 4, "2013" }, { PO_perm5, 5, "30124" }, { PO_swap, 2, "10" }, { PO_swap2, 4, "2301" }, { PO_rot3l, 3, "120" }, { PO_rot3r, 3, "201" },
        { PO_rot4l, 4, "1230" }, { PO_rot5l, 5, "12340" } };
    PTicket was[5];

    for (unsigned i = 0; i < sizeof(moves) / sizeof(moves[0]); i++) {
        if (moves[i].op != op)
            continue;
        *top -= moves[i].takes;
        for (int k = 0; k < moves[i].takes; k++)
            was[k] = (*top)[k];
        for (const char *from = moves[i].gives; *from; from++)
            *(*top)++ = was[*from - '0'];
        return true;
    }
    return false;
}

/// `object.#name`, which has to be there.
static P_SMALL PTicket ev_private(PDesk *d, PTicket object, PName name)
{
    PTicket value;

    if (door_kind(d, object) != P_OBJECT || (door_pass(d, object), door_own(d, object, name, &value)) != P_VALUE)
        door_refuse(d, P_WHY("a private name that is not there"));
    return value;
}
/// Gives something new a private name, which it may not have yet.
static P_SMALL void ev_define_private(PDesk *d, PTicket object, PName name, PTicket value)
{
    PTicket held;

    if (door_kind(d, object) != P_OBJECT || !door_is_made(d, object) || door_own(d, object, name, &held) != P_NOT_THERE)
        door_refuse(d, P_WHY("a private name for something that was there"));
    door_put(d, object, name, value);
}
/// The private name that says of which class the private methods of an object are.
static P_SMALL PName ev_brand(PDesk *d, PTicket home) { return ev_name(d, ev_private(d, home, door_word(d, P_WORD_BRAND))); }

/// The prototype as a value.
static P_SMALL PTicket ev_above(PDesk *d, PTicket object)
{
    if (door_kind(d, object) != P_OBJECT)
        door_refuse(d, P_WHY("the prototype of something simple"));
    door_pass(d, object);
    PTicket above = door_proto(d, object);
    return above == P_NO_TICKET ? door_simple(d, P_NULL, false) : above;
}

/// `new function(...argv)`.
static P_SMALL PTicket ev_construct(PDesk *d, PTicket function, PTicket new_target, int argc, const PTicket *argv)
{
    const bool is_derived = door_code(d, function).is_derived;
    PTicket made = P_NO_TICKET;

    if (!door_constructs(d, function) || door_kind(d, new_target) != P_OBJECT)
        door_refuse(d, P_WHY("new of something else than a class"));
    if (!is_derived) {
        PTicket proto = ev_find(d, new_target, door_word(d, P_WORD_PROTOTYPE), new_target);
        if (proto == P_NO_TICKET || door_kind(d, proto) != P_OBJECT)
            door_refuse(d, P_WHY("a class without a prototype"));
        made = door_make(d, P_PLAIN, door_same(d, proto));
    }
    PTicket given = ev_call(d, function, made, new_target, argc, argv);
    return is_derived || door_kind(d, given) == P_OBJECT ? given : made;
}

/// What lies on the stack where the engine keeps a place to catch at.
enum { EV_CATCH = 0xfffe, EV_MOST_PLACES = 200 };
/// A call that runs: the arguments and variables, behind them the stack. `boxes`: the arguments and variables that other functions share.
typedef struct EvFrame {
    PCode code;
    PTicket function;
    PTicket places[EV_MOST_PLACES];
    PBox boxes[EV_MOST_PLACES];
} EvFrame;

/// P_NO_TICKET for a variable that is not there yet.
static P_SMALL PTicket ev_peek(PDesk *d, const EvFrame *f, int i) { return f->boxes[i] == P_NO_BOX ? f->places[i] : door_look(d, f->boxes[i]); }
static P_SMALL PTicket ev_there(PDesk *d, PTicket value)
{
    if (value == P_NO_TICKET)
        door_refuse(d, P_WHY("a variable that is not there yet"));
    return value;
}
static P_SMALL PTicket ev_load(PDesk *d, const EvFrame *f, int i) { return ev_there(d, ev_peek(d, f, i)); }
static P_SMALL void ev_store(PDesk *d, EvFrame *f, int i, PTicket value)
{
    if (f->boxes[i] == P_NO_BOX)
        f->places[i] = value;
    else
        door_write(d, f->boxes[i], value);
}

/// Makes a function that stands in the one that runs. They share the variables that both use.
static P_SMALL PTicket ev_close(PDesk *d, EvFrame *f, int constant)
{
    PTicket made = door_close(d, &f->code, constant);
    const int count = door_code(d, made).captured_count;

    for (int i = 0; i < count; i++) {
        int place;
        const PCaptured from = door_captures(d, made, i, &place);
        if (from == P_OF_FUNCTION) {
            door_capture(d, made, door_captured(d, f->function, place));
            continue;
        }
        place += from == P_OF_LOCAL ? f->code.arg_count : 0;
        if (f->boxes[place] == P_NO_BOX)
            f->boxes[place] = door_box(d, f->places[place]);
        door_capture(d, made, f->boxes[place]);
    }
    return made;
}

/// Whether an object itself has a name.
static P_SMALL PTicket ev_owns(PDesk *d, PTicket object, PTicket key)
{
    const PName name = ev_name(d, key);
    PTicket held;

    if (door_kind(d, object) != P_OBJECT)
        door_refuse(d, P_WHY("a name of a simple value"));
    if (door_pass(d, object) == P_GLOBAL)
        door_refuse(d, P_WHY("whether there is a global name"));
    return ev_bool(d, door_own(d, object, name, &held) != P_NOT_THERE);
}

/// `Object.keys(from)`, and the values, and both in pairs.
static P_SMALL PTicket ev_names(PDesk *d, PEngine which, PTicket from)
{
    PTicket all = ev_list(d, 0, NULL), pair[2];
    PFound found;
    PName name;

    if (door_kind(d, from) != P_OBJECT)
        door_refuse(d, P_WHY("the names of something simple"));
    for (int i = 0; (found = door_next(d, from, i, &name, which == P_KEYS ? NULL : &pair[1])) != P_NOT_THERE; i++) {
        door_step(d);
        if (!name)
            continue;
        pair[0] = door_text(d, name);
        if (found == P_GETS)
            pair[1] = ev_call(d, pair[1], from, P_NO_TICKET, 0, &from);
        ev_push(d, all, which == P_ENTRIES ? ev_list(d, 2, pair) : pair[which == P_VALUES]);
    }
    return all;
}

/// `function.apply(this_value, list)`, or `new` with `new_target`.
static P_SMALL PTicket ev_apply(PDesk *d, PTicket function, PTicket this_value, PTicket new_target, PTicket list)
{
    PTicket given[EV_MOST_PLACES];
    const int count = door_kind(d, list) == P_OBJECT ? door_count(d, list) : EV_MOST_PLACES;

    if (count >= EV_MOST_PLACES)
        door_refuse(d, P_WHY("apply with something else than a list"));
    for (int i = 0; i < count; i++)
        given[i] = ev_item(d, list, i);
    return new_target == P_NO_TICKET ? ev_call(d, function, this_value, P_NO_TICKET, count, given) : ev_construct(d, function, new_target, count, given);
}

/// The functions that call another one for each element of a list. That one can put elements behind the last one, which are not walked, and exchange others, which are met as they are by then.
static P_SMALL PTicket ev_each(PDesk *d, PEngine which, PTicket list, PTicket function, PTicket second, bool has_second)
{
    const PTicket all = ev_list(d, 0, NULL);
    PTicket sum = second;
    int i = 0;

    if (door_kind(d, list) != P_OBJECT)
        door_refuse(d, P_WHY("something else than a list"));
    const int count = door_count(d, list);
    door_code(d, function);
    if (which == P_MAPS || which == P_FLAT_MAPS || which == P_FILTERS) {
        ev_usual(d, list, P_WORD_CONSTRUCTOR);
        door_breeds(d);
    }
    if (which == P_REDUCES && !has_second)
        sum = ev_item(d, list, i++);
    for (; i < count; i++) {
        const PTicket given[] = { sum, ev_item(d, list, i), door_number(d, i), list };
        const PTicket got = which == P_REDUCES ? ev_call(d, function, ev_undefined(d), P_NO_TICKET, 4, given) : ev_call(d, function, second, P_NO_TICKET, 3, given + 1);
        if (which == P_REDUCES)
            sum = got;
        else if (which == P_FLAT_MAPS && door_kind(d, got) == P_OBJECT && door_pass(d, got) == P_LIST)
            for (int k = 0; k < door_count(d, got); k++)
                ev_push(d, all, ev_item(d, got, k));
        else if (which == P_MAPS || which == P_FLAT_MAPS)
            ev_push(d, all, got);
        else if (which != P_FOR_EACH && door_truth(d, got) == (which != P_EVERY)) {
            if (which != P_FILTERS)
                return ev_bool(d, which == P_SOME);
            ev_push(d, all, given[1]);
        }
    }
    return which == P_REDUCES ? sum : which == P_FOR_EACH ? ev_undefined(d) : which == P_SOME || which == P_EVERY ? ev_bool(d, which == P_EVERY) : all;
}

/// `list.join(between)`, for elements that need no script to be a text.
static P_SMALL PTicket ev_join(PDesk *d, PTicket list, PTicket between)
{
    PTicket text = door_text(d, door_word(d, P_WORD_EMPTY));

    if (door_kind(d, list) != P_OBJECT)
        door_refuse(d, P_WHY("something else than a list"));
    if (door_kind(d, between) == P_UNDEFINED)
        between = door_comma(d);
    if (door_kind(d, between) != P_STRING)
        door_refuse(d, P_WHY("joined with something else than a text"));
    door_alone(d);
    for (int i = 0; i < door_count(d, list); i++) {
        const PTicket item = ev_item(d, list, i);
        if (i)
            text = door_compute(d, PO_add, text, between);
        if (!i && door_kind(d, item) == P_STRING)
            text = item;
        else if (!ev_is_nothing(door_kind(d, item)))
            text = door_compute(d, PO_add, text, item);
    }
    return text;
}

/// Does what a function of the engine does. Each one says itself which values it takes, and refuses the others.
static P_SMALL PTicket ev_engine(PDesk *d, PEngine which, PTicket function, PTicket this_value, int argc, const PTicket *argv)
{
    const PTicket first = argc > 0 ? argv[0] : ev_undefined(d), second = argc > 1 ? argv[1] : ev_undefined(d);

    switch (which) {
    case P_CALLS: return ev_call(d, this_value, first, P_NO_TICKET, argc > 0 ? argc - 1 : 0, argv + 1);
    case P_APPLIES: return ev_is_nothing(door_kind(d, second)) ? ev_call(d, this_value, first, P_NO_TICKET, 0, argv) : ev_apply(d, this_value, first, P_NO_TICKET, second);
    case P_HAS_OWN_PROPERTY: return ev_owns(d, this_value, first);
    case P_HAS_OWN: return ev_owns(d, first, second);
    case P_PROTOTYPE_OF: return ev_above(d, first);
    case P_IS_LIST: return ev_bool(d, door_kind(d, first) == P_OBJECT && door_pass(d, first) == P_LIST);
    case P_KEYS: case P_VALUES: case P_ENTRIES: return ev_names(d, which, first);
    case P_ASSIGNS:
        if (!door_is_made(d, first))
            door_refuse(d, P_WHY("a write to something that was there"));
        for (int i = 1; i < argc; i++)
            ev_copy(d, first, argv[i], ev_undefined(d), true);
        return first;
    case P_WALKS_KEYS: case P_WALKS_VALUES: case P_WALKS_ENTRIES:
        if (door_kind(d, this_value) != P_OBJECT || door_pass(d, this_value) != P_LIST)
            door_refuse(d, P_WHY("something else than a list"));
        return door_steps(d, this_value, which);
    case P_PUSHES:
        if (!door_is_made(d, this_value) || door_pass(d, this_value) != P_LIST)
            door_refuse(d, P_WHY("a write to something that was there"));
        door_takes(d, this_value);
        for (int i = 0; i < argc; i++)
            ev_set(d, this_value, door_index(d, door_count(d, this_value)), argv[i]);
        return door_number(d, door_count(d, this_value));
    case P_JOINS: return ev_join(d, this_value, first);
    case P_MAPS: case P_FLAT_MAPS: case P_FILTERS: case P_SOME: case P_EVERY: case P_FOR_EACH: case P_REDUCES: return ev_each(d, which, this_value, first, second, argc > 1);
    case P_FREEZES:
        if (door_kind(d, first) == P_OBJECT)
            door_freeze(d, first);
        return first;
    case P_SIMPLY:
        if (door_kind(d, this_value) != P_STRING)
            door_refuse(d, P_WHY("something else than texts"));
        for (int i = 0; i < argc; i++)
            door_same(d, argv[i]);
        return door_simply(d, function, door_same(d, this_value), argc, argv);
    case P_REPLACES:
        if (door_kind(d, this_value) != P_STRING || door_kind(d, second) != P_STRING)
            door_refuse(d, P_WHY("something else than texts"));
        return door_replace(d, function, door_same(d, this_value), first, door_same(d, second));
    default: door_refuse(d, P_WHY("a function of the engine that is not called"));
    }
}

/// Runs a function and says what it gives back. `this_value` is P_NO_TICKET where the class above has to make it first, `new_target` where nobody says `new`.
static P_SMALL PTicket ev_call(PDesk *d, PTicket function, PTicket this_value, PTicket new_target, int argc, const PTicket *argv)
{
    EvFrame frame, *f = &frame;
    PTicket held;
    PEngine which;

    door_enter(d);
    f->code = door_code(d, function);
    if (!f->code.code && !f->code.engine)
        door_refuse(d, P_WHY("a function whose body nobody has read"));
    f->function = function;
    if (f->code.engine) {
        if (new_target != P_NO_TICKET || this_value == P_NO_TICKET)
            door_refuse(d, P_WHY("new of a function of the engine"));
        held = ev_engine(d, f->code.engine, function, this_value, argc, argv);
        door_leave(d);
        return held;
    }
    const PCode code = f->code;
    const int locals = code.arg_count, first = locals + code.var_count;
    if (first + code.stack_size + 2 > EV_MOST_PLACES)
        door_refuse(d, P_WHY("a large frame"));
    PTicket *sp = f->places + first;
    for (int i = 0; i < first; i++) {
        f->places[i] = i < argc && i < locals ? argv[i] : ev_undefined(d);
        f->boxes[i] = P_NO_BOX;
    }
    for (int at = 0;;) {
        const PStep step = ev_decode(code.code, at);
        const int n = step.n;
        door_step(d);
        at = step.next;
#define EV_ONE(value) sp[-1] = (value); break
#define EV_TWO(value) sp[-2] = (value); sp--; break
        switch (step.op) {
        case PO_nop: break;
        case PO_push_i32: *sp++ = door_number(d, n); break;
        case PO_push_const: *sp++ = door_constant(d, &code, n); break;
        case PO_push_atom_value: *sp++ = door_text(d, n); break;
        case PO_push_empty_string: *sp++ = door_text(d, door_word(d, P_WORD_EMPTY)); break;
        case PO_undefined: *sp++ = door_simple(d, P_UNDEFINED, false); break;
        case PO_null: *sp++ = door_simple(d, P_NULL, false); break;
        case PO_push_false: case PO_push_true: *sp++ = ev_bool(d, step.op == PO_push_true); break;
        case PO_push_this:
            if (!code.is_strict && door_kind(d, ev_there(d, this_value)) != P_OBJECT)
                door_refuse(d, P_WHY("this is made an object"));
            *sp++ = ev_there(d, this_value);
            break;
        case PO_drop: sp--; break;
        case PO_get_arg: *sp++ = ev_load(d, f, n); break;
        case PO_put_arg: ev_store(d, f, n, *--sp); break;
        case PO_set_arg: ev_store(d, f, n, sp[-1]); break;
        case PO_set_loc_uninitialized: ev_store(d, f, locals + n, P_NO_TICKET); break;
        case PO_get_loc0_loc1: *sp++ = ev_load(d, f, locals); *sp++ = ev_load(d, f, locals + 1); break;
        case PO_get_loc: case PO_get_loc_check: *sp++ = ev_load(d, f, locals + n); break;
        case PO_put_loc_check: ev_load(d, f, locals + n); ev_store(d, f, locals + n, *--sp); break;
        case PO_put_loc_check_init:
            if (ev_peek(d, f, locals + n) != P_NO_TICKET)
                door_refuse(d, P_WHY("this is made twice"));
            ev_store(d, f, locals + n, *--sp);
            break;
        case PO_put_loc: ev_store(d, f, locals + n, *--sp); break;
        case PO_set_loc: ev_store(d, f, locals + n, sp[-1]); break;
        case PO_close_loc: f->places[locals + n] = ev_peek(d, f, locals + n); f->boxes[locals + n] = P_NO_BOX; break;
        case PO_inc_loc: case PO_dec_loc: case PO_add_loc: {
            const PTicket was = ev_load(d, f, locals + n);
            ev_store(d, f, locals + n, step.op == PO_add_loc ? door_compute(d, PO_add, was, *--sp) : door_compute(d, step.op == PO_inc_loc ? PO_inc : PO_dec, was, was));
            break;
        }
        case PO_get_var_ref: case PO_get_var_ref_check: *sp++ = ev_there(d, door_cell(d, function, n)); break;
        case PO_put_var_ref: case PO_set_var_ref: case PO_put_var_ref_check: case PO_put_var_ref_check_init: {
            const PBox box = door_captured(d, function, n);
            if ((step.op == PO_put_var_ref_check && door_look(d, box) == P_NO_TICKET) || (step.op == PO_put_var_ref_check_init && door_look(d, box) != P_NO_TICKET))
                door_refuse(d, P_WHY("a variable that is not there yet, or is there already"));
            door_write(d, box, sp[-1]);
            sp -= step.op != PO_set_var_ref;
            break;
        }
        case PO_get_var: *sp++ = ev_global(d, n); break;
        case PO_get_field: EV_ONE(ev_get(d, sp[-1], n));
        case PO_get_field2: sp[0] = ev_get(d, sp[-1], n); sp++; break;
        case PO_get_length: EV_ONE(ev_get(d, sp[-1], door_word(d, P_WORD_LENGTH)));
        case PO_get_array_el: EV_TWO(ev_get(d, sp[-2], ev_name(d, sp[-1])));
        case PO_in:
            if (door_kind(d, sp[-1]) != P_OBJECT)
                door_refuse(d, P_WHY("in something simple"));
            {
                PName name = ev_name(d, sp[-2]);
                PFound found = P_NOT_THERE;
                for (PTicket up = sp[-1]; up != P_NO_TICKET && found == P_NOT_THERE; up = door_proto(d, up)) {
                    door_step(d);
                    if (door_pass(d, up) == P_GLOBAL)
                        door_refuse(d, P_WHY("whether there is a global name"));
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
        case PO_return: door_leave(d); return sp[-1];
        case PO_return_undef: door_leave(d); return ev_undefined(d);
        case PO_call: case PO_tail_call: case PO_call_method: case PO_tail_call_method: {
            const bool is_method = step.op == PO_call_method || step.op == PO_tail_call_method;
            sp -= n + 1 + is_method;
            *sp = ev_call(d, sp[is_method], is_method ? *sp : ev_undefined(d), P_NO_TICKET, n, sp + 1 + is_method);
            sp++;
            if (step.op == PO_call || step.op == PO_call_method)
                break;
            door_leave(d);
            return sp[-1];
        }
        case PO_call_constructor:
            sp -= n + 2;
            *sp = ev_construct(d, sp[0], sp[1], n, sp + 2);
            sp++;
            break;
        case PO_apply:
            sp[-3] = ev_apply(d, sp[-3], sp[-2], n & 1 ? sp[-2] : P_NO_TICKET, sp[-1]);
            sp -= 2;
            break;
        case PO_fclosure: *sp++ = ev_close(d, f, n); break;
        case PO_set_name: case PO_set_name_computed: door_set_home(d, sp[-1], door_home(d, sp[-1])); break;
        case PO_set_home_object: door_set_home(d, sp[-1], sp[-2]); break;
        case PO_define_method:
            if (code.code[at - 1] != 4)
                door_refuse(d, P_WHY("a getter or a hidden method is made"));
            door_set_home(d, sp[-1], sp[-2]);
            door_put(d, sp[-2], n, sp[-1]);
            sp--;
            break;
        case PO_special_object:
            if (n != P_THIS_FUNCTION && n != P_NEW_TARGET && n != P_HOME_OBJECT)
                door_refuse(d, P_WHY("a special object"));
            *sp++ = n == P_THIS_FUNCTION ? function : n == P_HOME_OBJECT ? door_home(d, function) : new_target == P_NO_TICKET ? ev_undefined(d) : new_target;
            break;
        case PO_get_super: EV_ONE(ev_above(d, sp[-1]));
        case PO_get_super_value:
            if (door_kind(d, sp[-2]) != P_OBJECT)
                door_refuse(d, P_WHY("a name of a simple value"));
            held = ev_find(d, sp[-2], ev_name(d, sp[-1]), sp[-3]);
            sp -= 2;
            sp[-1] = held == P_NO_TICKET ? ev_undefined(d) : held;
            break;
        case PO_check_ctor: case PO_init_ctor:
            if (new_target == P_NO_TICKET)
                door_refuse(d, P_WHY("a class that is called"));
            if (step.op == PO_init_ctor)
                *sp++ = ev_construct(d, ev_above(d, function), new_target, argc, argv);
            break;
        case PO_check_ctor_return: {
            const PKind kind = door_kind(d, sp[-1]);
            if (kind != P_OBJECT && kind != P_UNDEFINED)
                door_refuse(d, P_WHY("a class that gives something simple"));
            *sp++ = ev_bool(d, kind != P_OBJECT);
            break;
        }
        case PO_get_private_field: EV_TWO(ev_private(d, sp[-2], ev_name(d, sp[-1])));
        case PO_put_private_field: {
            const PName name = ev_name(d, sp[-1]);
            ev_private(d, sp[-3], name);
            door_put(d, sp[-3], name, sp[-2]);
            sp -= 3;
            break;
        }
        case PO_define_private_field: ev_define_private(d, sp[-3], ev_name(d, sp[-2]), sp[-1]); sp -= 2; break;
        case PO_add_brand: ev_define_private(d, sp[-2], ev_brand(d, sp[-1]), ev_undefined(d)); sp -= 2; break;
        case PO_check_brand: ev_private(d, sp[-2], ev_brand(d, door_home(d, sp[-1]))); break;
        case PO_for_of_start: ev_walk(d, sp - 1, &which); sp[0] = which - P_WALKS_KEYS; sp[1] = EV_CATCH; sp += 2; break;
        case PO_for_of_next: {
            PTicket *over = sp - 3 - n;
            const bool is_done = *over == P_NO_TICKET || over[1] / 3 >= door_count(d, *over);
            *sp++ = is_done ? ev_undefined(d) : ev_step(d, *over, over[1] / 3, P_WALKS_KEYS + over[1] % 3);
            over[1] += 3;
            *sp++ = ev_bool(d, is_done);
            if (is_done)
                *over = P_NO_TICKET;
            break;
        }
        case PO_iterator_close: sp -= 3; break;
        case PO_catch: *sp++ = EV_CATCH; break;
        case PO_nip_catch:
            if (sp[-2] != EV_CATCH)
                door_refuse(d, P_WHY("something lies on a place to catch at"));
            EV_TWO(sp[-1]);
        case PO_object: *sp++ = ev_make(d, P_PLAIN); break;
        case PO_object_from: {
            PTicket made = ev_make(d, P_PLAIN);
            sp -= n;
            for (int i = 0; i < n; i++, at += 5)
                door_put(d, made, ev_read(code.code + at + 1, 4), sp[i]);
            *sp++ = made;
            break;
        }
        case PO_array_from: sp -= n; *sp = ev_list(d, n, sp); sp++; break;
        case PO_rest: {
            const int from = n < argc ? n : argc;
            *sp++ = ev_list(d, argc - from, argv + from);
            break;
        }
        case PO_define_field: door_put(d, sp[-2], n, sp[-1]); sp--; break;
        case PO_define_array_el: door_put(d, sp[-3], ev_name(d, sp[-2]), sp[-1]); sp--; break;
        case PO_put_field: ev_set(d, sp[-2], n, sp[-1]); sp -= 2; break;
        case PO_put_array_el: ev_set(d, sp[-3], ev_name(d, sp[-2]), sp[-1]); sp -= 3; break;
        case PO_get_array_el2: EV_ONE(ev_get(d, sp[-2], ev_name(d, sp[-1])));
        case PO_regexp: EV_TWO(door_expression(d, sp[-2], sp[-1]));
        case PO_append: {
            const int from = door_count(d, sp[-3]), count = ev_walk(d, sp - 1, &which);
            if (!door_compare(d, P_STRICT, sp[-2], door_number(d, from)))
                door_refuse(d, P_WHY("a list with holes"));
            for (int i = 0; i < count; i++)
                ev_push(d, sp[-3], ev_step(d, sp[-1], i, which));
            sp[-2] = door_number(d, from + count);
            sp--;
            break;
        }
        case PO_copy_data_properties: ev_copy(d, sp[-1 - (n & 3)], sp[-1 - (n >> 2 & 7)], sp[-1 - (n >> 5 & 7)], false); break;
        case PO_to_object:
            if (door_kind(d, sp[-1]) != P_OBJECT)
                door_refuse(d, P_WHY("an object of something simple"));
            break;
        case PO_to_propkey: case PO_to_propkey2: ev_name(d, sp[-1]); break;
        default:
            if (!ev_moves(step.op, &sp))
                door_refuse(d, P_WHY("an operation that is in no table"));
        }
#undef EV_ONE
#undef EV_TWO
    }
}

/// The call itself. Says what the function gives back.
static P_SMALL PTicket ev_begin(PDesk *d)
{
    PTicket given[EV_MOST_PLACES];
    const int argc = door_argument_count(d);

    if (argc > EV_MOST_PLACES)
        door_refuse(d, P_WHY("very many arguments"));
    for (int i = 0; i < argc; i++)
        given[i] = door_argument(d, i);
    return ev_call(d, door_function(d), door_this(d), P_NO_TICKET, argc, given);
}
