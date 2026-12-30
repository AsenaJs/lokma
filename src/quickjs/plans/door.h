/// The other side of the wall (wall.h): writes the lines of a plan while the evaluator asks, and answers each question by running its line.
#include <setjmp.h>
#include "line.h"
#include "wall.h"

/// What is behind a ticket. A `constant` is the same in every call, because it stands in the program or was asked for (door_same), and gets a slot only
/// when a line needs one.
typedef struct PKnown {
    JSValue v;
    int32_t slot;
    uint8_t kind, truth;
    bool constant, has_kind, has_truth, is_coded;
    /// Its slot owns it, and one of those who want it has taken it.
    bool is_owned, is_taken;
    /// The passport that it was let in with, or P_NOTHING, and for a list the number of its elements.
    uint16_t passport, count;
    /// Where it lies on paper, or P_NOTHING if it was there before.
    uint16_t paper;
    /// The next constant in the same place of `constants`.
    PTicket next;
    PPass pass;
} PKnown;

/// Something that the call makes. Its properties are the entries from `at` on, and there is room for `room`.
typedef struct PPaper {
    PTicket proto;
    uint16_t count, room, at;
    bool is_busy, is_frozen;
    /// Of a function: its code and the object that it is a method of. Its entries are the boxes of its captured variables.
    PTicket home;
    const JSFunctionBytecode *b;
} PPaper;
/// A captured variable: its value, or variable `i` of a function that was there, which is not read before somebody wants it.
typedef struct PVariable {
    PTicket value, of;
    uint16_t i;
} PVariable;
typedef struct PEntry {
    PName name;
    PTicket value;
} PEntry;

/// The largest plan of Drizzle needs 800 tickets, 1,500 lines and 1,400 entries, one of `tsc` 230 and 1,050. Twice that has room here. The desk is what a rehearsal costs in memory, see p_has_room().
enum { P_MOST_TICKETS = 2500, P_MOST_SLOTS = 1200, P_MOST_LINES = 3000, P_MOST_HELD = 500, P_MOST_PASSPORTS = 250, P_MOST_STEPS = 50000, P_HEADS = 256, P_MOST_PAPERS = 1000, P_MOST_ENTRIES = 4000,
    P_MOST_SOURCES = 1000, P_MOST_BOXES = 800, P_MOST_DEPTH = 60, P_STACK = 200 << 10 };
struct PDesk {
    JSContext *ctx;
    const JSFunctionBytecode *b;
    int argc, steps, known_count, slot_count, line_count, settled_count, held_count, passport_count, paper_count, entry_count, source_count, box_count, depth;
    /// Whether it was asked how lists are walked, what the engine makes of them, whether one is being joined, and how expressions match.
    bool walks, breeds, is_alone, finds;
    const char *why;
    jmp_buf out;
    PKnown known[P_MOST_TICKETS];
    JSValue slots[P_MOST_SLOTS];
    /// The ticket of each slot, and where the search for a line that fills one begins and goes on.
    PTicket ticket_of[P_MOST_SLOTS];
    PLine lines[P_MOST_LINES], settled[P_MOST_PASSPORTS];
    uint16_t heads[P_HEADS], before[P_MOST_LINES];
    PTicket constants[P_HEADS];
    JSValue held[P_MOST_HELD];
    PPassport passports[P_MOST_PASSPORTS];
    PPaper papers[P_MOST_PAPERS];
    PEntry entries[P_MOST_ENTRIES];
    uint16_t sources[P_MOST_SOURCES];
    PVariable boxes[P_MOST_BOXES];
};

static P_SMALL _Noreturn void door_refuse(PDesk *d, const char *why)
{
    d->why = why;
    longjmp(d->out, 1);
}
static P_SMALL void door_step(PDesk *d)
{
    if (++d->steps > P_MOST_STEPS)
        door_refuse(d, P_WHY("too long"));
}

static P_SMALL PTicket p_ticket(PDesk *d, JSValue v, int slot, bool constant)
{
    if (d->known_count == P_MOST_TICKETS)
        door_refuse(d, P_WHY("too large"));
    d->known[d->known_count] = (PKnown){ .v = v, .slot = slot, .constant = constant, .passport = P_NOTHING, .paper = P_NOTHING };
    return d->known_count++;
}
/// A value that is the same in every call has one ticket, however often it is met, so that nothing is asked of it twice.
static P_SMALL PTicket p_constant(PDesk *d, JSValue v)
{
    const uint64_t bits = JS_VALUE_HAS_REF_COUNT(v) ? (uintptr_t)JS_VALUE_GET_PTR(v) >> 4 : (uint32_t)JS_VALUE_GET_INT(v);
    PTicket *head = &d->constants[(bits ^ bits >> 8 ^ JS_VALUE_GET_TAG(v) * 37u) % P_HEADS];

    for (PTicket t = *head; t != P_NO_TICKET; t = d->known[t].next)
        if (p_is_same(d->known[t].v, v))
            return t;
    PTicket t = p_ticket(d, v, -1, true);
    d->known[t].next = *head;
    return *head = t;
}
/// Asked in front of whatever makes a value that is held next: p_hold() leaves the rehearsal when there is no room, and nobody would let go of the value.
static P_SMALL void p_need_room_to_hold(PDesk *d)
{
    if (d->held_count == P_MOST_HELD)
        door_refuse(d, P_WHY("too large"));
}
/// Holds a value for the plan. Whoever writes down a place has to have been here.
static P_SMALL uint16_t p_hold(PDesk *d, JSValue v)
{
    for (int i = 0; i < d->held_count; i++)
        if (p_is_same(d->held[i], v))
            return i;
    p_need_room_to_hold(d);
    d->held[d->held_count] = js_dup(v);
    return d->held_count++;
}
static P_SMALL uint16_t p_new_slot(PDesk *d, JSValue v, PTicket ticket)
{
    if (d->slot_count == P_MOST_SLOTS)
        door_refuse(d, P_WHY("too large"));
    d->slots[d->slot_count] = v;
    d->ticket_of[d->slot_count] = ticket;
    return d->slot_count++;
}
static P_SMALL PLine *p_write(PDesk *d, PLine line)
{
    if (d->line_count == P_MOST_LINES)
        door_refuse(d, P_WHY("too large"));
    d->lines[d->line_count] = line;
    return &d->lines[d->line_count++];
}
/// The lines run here with the code of the replay.
static P_SMALL bool p_fill_once(PDesk *d, const PLine *line) { return p_runs(d->ctx, (PHeld){ d->held, d->passports }, *line, d->slots); }
/// The answer that a line has to have for the replay to go on. 0xff if there is none.
static P_SMALL uint8_t p_ask_once(PDesk *d, PLine line, const JSValue *s)
{
    for (line.k = 0; line.k <= P_SYMBOL && !d->ctx->rt->plans->is_stopped; line.k++)
        if (p_runs(d->ctx, (PHeld){ d->held, d->passports }, line, (JSValue *)s))
            return line.k;
    return 0xff;
}

static P_SMALL uint16_t p_slot_of(PDesk *d, PTicket t)
{
    PKnown *known = &d->known[t];
    if (known->slot < 0 && known->paper != P_NOTHING)
        door_refuse(d, P_WHY("something new where something old is wanted"));
    if (known->slot < 0) {
        PLine line = { P_LET, 0, 0, p_hold(d, known->v), p_new_slot(d, JS_UNDEFINED, t) };
        p_fill_once(d, p_write(d, line));
        known->slot = line.to;
    }
    return known->slot;
}
/// Writes a question and answers it by running the line. What is asked of a constant that never changes is answered in the same way, and the line is not
/// kept: its answer is the same in every call. Which kind a value is needs no line of its own either if the next one asks for more.
static P_SMALL uint8_t p_question(PDesk *d, PLineOp op, PTicket a, uint16_t b, uint16_t to, bool is_fixed)
{
    uint8_t answer;

    if (is_fixed && d->known[a].constant)
        answer = p_ask_once(d, (PLine){ op, 0, 0, b, to }, &d->known[a].v);
    else {
        const uint16_t slot = p_slot_of(d, a);
        if (d->line_count && d->lines[d->line_count - 1].op == P_KIND && d->lines[d->line_count - 1].a == slot && (op == P_PASS || op == P_SAME || op == P_TEXT || op == P_CODE))
            d->line_count--;
        PLine *line = p_write(d, (PLine){ op, 0, slot, b, to });
        answer = line->k = p_ask_once(d, *line, d->slots);
    }
    if (answer == 0xff)
        door_refuse(d, P_WHY("a question without an answer"));
    return answer;
}
/// Asks what is known already, and what has to be so in each call that the plan answers.
static P_SMALL void p_insist(PDesk *d, PLineOp op, PTicket a, uint16_t b, uint16_t to, bool is_fixed)
{
    if (p_question(d, op, a, b, to, is_fixed) != 1)
        door_refuse(d, P_WHY("something was not as it looked"));
}
/// Reads something that was there, or finds the slot where it was read already.
static P_SMALL PTicket p_read(PDesk *d, PLineOp op, PTicket from, uint16_t place)
{
    const uint16_t a = p_slot_of(d, from);
    uint16_t *head = &d->heads[(a * 31u + place * 7u + op) % P_HEADS];

    for (int i = *head; i != P_NOTHING; i = d->before[i])
        if (d->lines[i].op == op && d->lines[i].a == a && d->lines[i].b == place)
            return d->ticket_of[d->lines[i].to];
    PTicket t = p_ticket(d, JS_UNDEFINED, -1, false);
    PLine *line = p_write(d, (PLine){ op, 0, a, place, p_new_slot(d, JS_UNDEFINED, t) });
    if (!p_fill_once(d, line))
        door_refuse(d, P_WHY("a variable that is not there yet"));
    d->before[d->line_count - 1] = *head;
    *head = d->line_count - 1;
    d->known[t].v = d->slots[line->to];
    d->known[t].slot = line->to;
    return t;
}

static P_SMALL void door_enter(PDesk *d)
{
    if (++d->depth > P_MOST_DEPTH)
        door_refuse(d, P_WHY("too many calls in each other"));
}
static P_SMALL void door_leave(PDesk *d) { d->depth--; }
static P_SMALL PTicket door_function(PDesk *d) { return 0; }
/// The functions of the engine that the evaluator knows, or P_NO_ENGINE. A row says which one it is, what evaluate.h does for it stands in ev_engine().
static P_SMALL PEngine p_engine_of(const JSObject *p)
{
    static const struct {
        const void *function;
        uint8_t magic, which;
    } rows[] = {
        { js_function_hasInstance, 0, P_HAS_INSTANCE }, { js_function_call, 0, P_CALLS }, { js_function_apply, 0, P_APPLIES }, { js_object_hasOwnProperty, 0, P_HAS_OWN_PROPERTY }, { js_object_hasOwn, 0, P_HAS_OWN },
        { js_object_getPrototypeOf, 0, P_PROTOTYPE_OF }, { js_array_isArray, 0, P_IS_LIST },
        { js_object_keys, JS_ITERATOR_KIND_KEY, P_KEYS }, { js_object_keys, JS_ITERATOR_KIND_VALUE, P_VALUES }, { js_object_keys, JS_ITERATOR_KIND_KEY_AND_VALUE, P_ENTRIES }, { js_object_assign, 0, P_ASSIGNS },
        { js_create_array_iterator, JS_ITERATOR_KIND_KEY, P_WALKS_KEYS }, { js_create_array_iterator, JS_ITERATOR_KIND_VALUE, P_WALKS_VALUES }, { js_create_array_iterator, JS_ITERATOR_KIND_KEY_AND_VALUE, P_WALKS_ENTRIES },
        { js_array_push, 0, P_PUSHES }, { js_array_join, 0, P_JOINS }, { js_array_map, 0, P_MAPS }, { js_array_flatten, 1, P_FLAT_MAPS }, { js_array_every, special_filter, P_FILTERS }, { js_array_every, special_some, P_SOME },
        { js_array_every, special_every, P_EVERY }, { js_array_every, special_forEach, P_FOR_EACH }, { js_array_reduce, special_reduce, P_REDUCES }, { js_get_this, 0, P_GIVES_THIS },
        { js_create_map_iterator, MAGIC_SET, P_WALKS_SET }, { js_map_iterator_next, MAGIC_SET, P_STEPS_OF_SET }, { js_string_replace, 0, P_REPLACES }, { js_object_seal, 1, P_FREEZES },
        { js_string_includes, 0, P_SIMPLY }, { js_string_split, 0, P_SIMPLY }, { js_string_trim, 3, P_SIMPLY },
    };

    for (size_t i = 0; i < countof(rows); i++)
        if ((const void *)p->u.cfunc.c_function.generic == rows[i].function && p->u.cfunc.magic == rows[i].magic)
            return rows[i].which;
    return P_NO_ENGINE;
}
static P_SMALL PEngine p_which_engine(PDesk *d, const JSObject *p)
{
    const PEngine which = p->u.cfunc.realm == d->ctx ? p_engine_of(p) : P_NO_ENGINE;
    if (which == P_NO_ENGINE)
        door_refuse(d, P_WHY("a function of the engine that is in no table"));
    return which;
}
/// A host is about to put another function into the object of one of the engine. A plan knows it by the object, so all plans go if it is one that they know.
static P_SMALL void p_is_exchanged(JSRuntime *rt, const JSObject *p)
{
    if (rt->plans && p_engine_of(p) != P_NO_ENGINE)
        p_forget_all(rt);
}
static P_SMALL PCode door_code(PDesk *d, PTicket t)
{
    const JSFunctionBytecode *b = d->b;

    if (d->known[t].paper != P_NOTHING) {
        b = d->papers[d->known[t].paper].b;
    } else if (t != door_function(d)) {
        const JSObject *p = JS_VALUE_GET_OBJ(d->known[t].v);
        if (door_kind(d, t) == P_OBJECT && p->class_id == JS_CLASS_C_FUNCTION)
            return (PCode){ .engine = p_which_engine(d, JS_VALUE_GET_OBJ(d->known[door_same(d, t)].v)) };
        if (d->known[t].kind != P_OBJECT || p->class_id != JS_CLASS_BYTECODE_FUNCTION)
            door_refuse(d, P_WHY("no function of a script is called"));
        b = p->u.func.function_bytecode;
        if (!d->known[t].is_coded)
            p_insist(d, P_CODE, t, p_hold(d, JS_MKPTR(JS_TAG_FUNCTION_BYTECODE, (void *)b)), 0, true);
        d->known[t].is_coded = true;
    }
    if (!b || b->func_kind != JS_FUNC_NORMAL || b->realm != d->ctx)
        door_refuse(d, P_WHY("a function of a rare kind"));
    if (js_is_unread(b))
        return (PCode){ .of = b };
    return (PCode){ b->byte_code_buf, b, b->arg_count, b->var_count, b->stack_size, b->closure_var_count, b->is_strict_mode, b->is_derived_class_constructor };
}
static P_SMALL PTicket door_this(PDesk *d) { return 1; }
static P_SMALL int door_argument_count(PDesk *d) { return d->argc; }
static P_SMALL PTicket door_argument(PDesk *d, int i) { return 2 + i; }
static P_SMALL PTicket door_number(PDesk *d, int32_t n) { return p_constant(d, js_int32(n)); }
static P_SMALL PTicket door_simple(PDesk *d, PKind kind, bool truth) { return p_constant(d, kind == P_NULL ? JS_NULL : kind == P_BOOL ? js_bool(truth) : JS_UNDEFINED); }
static P_SMALL PTicket door_text(PDesk *d, PName name)
{
    if (__JS_AtomIsTaggedInt(name) || d->ctx->rt->atom_array[name]->atom_type != JS_ATOM_TYPE_STRING)
        door_refuse(d, P_WHY("a text of a rare kind"));
    return p_constant(d, JS_MKPTR(JS_TAG_STRING, js_atom_string(d->ctx->rt, name)));
}
/// Something new that is the same in every call, or an exception. The plan holds it, and the caller does no more. There has to be room for it (p_need_room_to_hold).
static P_SMALL PTicket p_keep(PDesk *d, JSValue v)
{
    if (JS_IsException(v)) {
        p_drop_exception(d->ctx);
        door_refuse(d, P_WHY("an exception"));
    }
    if (JS_VALUE_HAS_REF_COUNT(v)) {
        const JSValue held = d->held[p_hold(d, v)];
        JS_FreeValue(d->ctx, v);
        v = held;
    }
    return p_constant(d, v);
}
static P_SMALL PTicket door_comma(PDesk *d)
{
    p_need_room_to_hold(d);
    return p_keep(d, js_new_string8_len(d->ctx, ",", 1));
}
static P_SMALL PTicket door_constant(PDesk *d, const PCode *in, uint32_t i)
{
    const JSValue v = ((const JSFunctionBytecode *)in->of)->cpool[i];
    if (!p_is_value(v))
        door_refuse(d, P_WHY("a constant that is no value"));
    return p_constant(d, v);
}
static P_SMALL PTicket door_globals(PDesk *d, bool declared) { return p_constant(d, declared ? d->b->realm->global_var_obj : d->b->realm->global_obj); }

static P_SMALL PKind door_kind(PDesk *d, PTicket t)
{
    if (!d->known[t].has_kind) {
        d->known[t].kind = p_question(d, P_KIND, t, 0, 0, true);
        d->known[t].has_kind = true;
    }
    if (d->known[t].kind == P_ODD)
        door_refuse(d, P_WHY("a value of a rare kind"));
    return d->known[t].kind;
}
static P_SMALL bool door_truth(PDesk *d, PTicket t)
{
    if (!d->known[t].has_truth) {
        d->known[t].truth = p_question(d, P_TRUTH, t, 0, 0, true);
        d->known[t].has_truth = true;
    }
    return d->known[t].truth;
}

/// The closed list of what anybody may look into.
static P_SMALL PPass p_let_in(PDesk *d, const JSObject *p)
{
    if (p == JS_VALUE_GET_OBJ(d->ctx->global_obj))
        return P_GLOBAL;
    if ((p->class_id == JS_CLASS_STRING || p->class_id == JS_CLASS_NUMBER || p->class_id == JS_CLASS_BOOLEAN) && p == JS_VALUE_GET_OBJ(d->ctx->class_proto[p->class_id]))
        return P_ABOVE_SIMPLE;
    if ((p->is_exotic && p->class_id != JS_CLASS_ARRAY) || p->is_HTMLDDA || p->shape->answers_names)
        door_refuse(d, P_WHY("an object that answers for its names itself"));
    switch (p->class_id) {
    case JS_CLASS_OBJECT: return P_PLAIN;
    case JS_CLASS_ARRAY: return P_LIST;
    case JS_CLASS_BYTECODE_FUNCTION: return P_SCRIPT;
    case JS_CLASS_C_FUNCTION: return P_ENGINE;
    case JS_CLASS_SET: return P_SET;
    default: door_refuse(d, P_WHY("an object of a rare class"));
    }
}
/// The number of the passport for objects like this one.
static P_SMALL int p_passport(PDesk *d, const JSObject *p)
{
    const PPassport own = { p->shape, p_word(p) };
    int i = 0;

    while (i < d->passport_count && (d->passports[i].shape != own.shape || d->passports[i].word != own.word))
        i++;
    if (i == d->passport_count) {
        if (i == P_MOST_PASSPORTS)
            door_refuse(d, P_WHY("too large"));
        js_dup_shape(own.shape);
        d->passports[d->passport_count++] = own;
    }
    return i;
}
/// Writes a question that is asked again only when the surroundings have moved.
static P_SMALL void p_settled(PDesk *d, PLine line)
{
    if (d->settled_count == P_MOST_PASSPORTS)
        door_refuse(d, P_WHY("too large"));
    d->settled[d->settled_count++] = line;
    if (p_ask_once(d, line, d->held) != 1)
        door_refuse(d, P_WHY("something was not as it looked"));
}
static P_SMALL PPass door_pass(PDesk *d, PTicket t)
{
    if (d->known[t].passport != P_NOTHING || d->known[t].paper != P_NOTHING)
        return d->known[t].pass;
    if (JS_VALUE_GET_TAG(d->known[t].v) != JS_TAG_OBJECT)
        door_refuse(d, P_WHY("no object"));
    const JSObject *p = JS_VALUE_GET_OBJ(d->known[t].v);
    const PPass pass = p_let_in(d, p);
    const int i = p_passport(d, p);
    uint32_t count = p->u.array.count;
    if (d->known[t].constant && js_is_surrounding(p)) {
        p_settled(d, (PLine){ P_PASS, 1, p_hold(d, d->known[t].v), i, 0 });
    } else {
        p_insist(d, P_PASS, t, i, 0, false);
    }
    if (pass == P_LIST) {
        if (p->fast_array)
            p_insist(d, P_COUNT, t, count, 0, false);
        else
            count = JS_VALUE_GET_INT(d->known[door_same(d, p_read(d, P_LOAD, t, 0))].v);
        if (count >= P_NOTHING || JS_VALUE_GET_TAG(p->prop[0].u.value) != JS_TAG_INT)
            door_refuse(d, P_WHY("a very long list"));
        d->known[t].count = count;
    }
    d->known[t].pass = pass;
    d->known[t].passport = i;
    d->known[t].kind = P_OBJECT;
    d->known[t].has_kind = true;
    return pass;
}
/// The object behind a ticket that was let in.
static P_SMALL JSObject *p_open(PDesk *d, PTicket t)
{
    if (d->known[t].passport == P_NOTHING)
        door_refuse(d, P_WHY("nobody has asked for the passport"));
    return JS_VALUE_GET_OBJ(d->known[t].v);
}

/// The entry that a name has in something made, or NULL. An element of a list is one without a name.
static P_SMALL PEntry *p_entry(PDesk *d, PTicket made, PName name)
{
    const PPaper *paper = &d->papers[d->known[made].paper];
    PEntry *entries = &d->entries[paper->at];

    if (d->known[made].pass >= P_STEPS)
        door_refuse(d, P_WHY("a name of something that has none here"));
    if (paper->b) {
        if (name == JS_ATOM_name || name == JS_ATOM_length || name == JS_ATOM_prototype)
            door_refuse(d, P_WHY("a name of a new function"));
        return NULL;
    }
    if (d->known[made].pass == P_LIST)
        return __JS_AtomIsTaggedInt(name) && __JS_AtomToUInt32(name) < paper->count ? &entries[__JS_AtomToUInt32(name)] : NULL;
    for (int i = 0; i < paper->count; i++)
        if (entries[i].name == name)
            return &entries[i];
    return NULL;
}
static P_SMALL PTicket door_make(PDesk *d, PPass pass, PTicket proto)
{
    if (d->paper_count == P_MOST_PAPERS)
        door_refuse(d, P_WHY("too large"));
    if (proto != P_NO_TICKET && !d->known[proto].constant)
        door_refuse(d, P_WHY("nobody has asked which prototype it is"));
    PTicket t = p_ticket(d, JS_UNDEFINED, -1, false);
    PKnown *known = &d->known[t];
    known->paper = d->paper_count;
    known->pass = pass;
    known->kind = P_OBJECT;
    known->truth = known->has_kind = known->has_truth = true;
    d->papers[d->paper_count++] = (PPaper){ .proto = proto, .at = d->entry_count, .home = P_NO_TICKET };
    return t;
}
static P_SMALL void p_add_entry(PDesk *d, PPaper *paper, PEntry entry)
{
    if (paper->count == paper->room) {
        const int room = paper->room * 2 + 4;
        const bool is_last = paper->at + paper->room == d->entry_count;
        if (d->entry_count + room > P_MOST_ENTRIES)
            door_refuse(d, P_WHY("too large"));
        if (!is_last)
            memcpy(&d->entries[d->entry_count], &d->entries[paper->at], paper->count * sizeof(PEntry));
        paper->at = is_last ? paper->at : d->entry_count;
        paper->room = room;
        d->entry_count = paper->at + room;
    }
    d->entries[paper->at + paper->count++] = entry;
}
static P_SMALL bool door_is_made(PDesk *d, PTicket t) { return d->known[t].paper != P_NOTHING; }
static P_SMALL void door_takes(PDesk *d, PTicket made)
{
    if (!door_is_made(d, made) || d->papers[d->known[made].paper].is_frozen)
        door_refuse(d, P_WHY("a write to something that was there"));
}
static P_SMALL void door_put(PDesk *d, PTicket made, PName name, PTicket value)
{
    door_takes(d, made);
    PEntry *entry = p_entry(d, made, name);
    if (entry) {
        entry->value = value;
        return;
    }
    PPaper *paper = &d->papers[d->known[made].paper];
    if (paper->b)
        door_refuse(d, P_WHY("a name of a new function"));
    if (d->known[made].pass == P_LIST ? name != __JS_AtomFromUInt32(paper->count) : __JS_AtomIsTaggedInt(name))
        door_refuse(d, P_WHY("a name that has an order of its own"));
    p_add_entry(d, paper, (PEntry){ name, value });
}
static P_SMALL void door_freeze(PDesk *d, PTicket made)
{
    if (!door_is_made(d, made) || (d->known[made].pass != P_PLAIN && d->known[made].pass != P_LIST))
        door_refuse(d, P_WHY("a write to something that was there"));
    d->papers[d->known[made].paper].is_frozen = true;
}
static P_SMALL PTicket door_close(PDesk *d, const PCode *in, uint32_t i)
{
    const JSFunctionBytecode *b = JS_VALUE_GET_PTR(((const JSFunctionBytecode *)in->of)->cpool[i]);
    PTicket t = door_make(d, P_SCRIPT, p_constant(d, d->ctx->function_proto));
    if (b->func_kind != JS_FUNC_NORMAL)
        door_refuse(d, P_WHY("a function of a rare kind"));
    d->papers[d->known[t].paper].b = b;
    return t;
}
static P_SMALL PCaptured door_captures(PDesk *d, PTicket made, int i, int *place)
{
    const JSClosureVar *cv = &d->papers[d->known[made].paper].b->closure_var[i];
    _Static_assert((int)P_OF_LOCAL == JS_CLOSURE_LOCAL && (int)P_OF_ARGUMENT == JS_CLOSURE_ARG && (int)P_OF_FUNCTION == JS_CLOSURE_REF, "the wall says it with its own words");
    if (cv->closure_type > JS_CLOSURE_REF)
        door_refuse(d, P_WHY("a captured variable of a rare kind"));
    *place = cv->var_idx;
    return (PCaptured)cv->closure_type;
}
static P_SMALL PBox p_new_box(PDesk *d, PVariable variable)
{
    if (d->box_count == P_MOST_BOXES)
        door_refuse(d, P_WHY("too large"));
    d->boxes[d->box_count] = variable;
    return d->box_count++;
}
static P_SMALL void door_capture(PDesk *d, PTicket made, PBox box) { p_add_entry(d, &d->papers[d->known[made].paper], (PEntry){ 0, box }); }
static P_SMALL PBox door_box(PDesk *d, PTicket value) { return p_new_box(d, (PVariable){ value, P_NO_TICKET }); }
static P_SMALL PBox door_captured(PDesk *d, PTicket function, int i)
{
    if (!door_is_made(d, function))
        return p_new_box(d, (PVariable){ P_NO_TICKET, function, i });
    return d->entries[d->papers[d->known[function].paper].at + i].value;
}
static P_SMALL PTicket door_look(PDesk *d, PBox box) { return d->boxes[box].of == P_NO_TICKET ? d->boxes[box].value : door_cell(d, d->boxes[box].of, d->boxes[box].i); }
static P_SMALL void door_write(PDesk *d, PBox box, PTicket value)
{
    if (d->boxes[box].of != P_NO_TICKET)
        door_refuse(d, P_WHY("a write to a captured variable"));
    d->boxes[box].value = value;
}
_Static_assert((int)P_THIS_FUNCTION == OP_SPECIAL_OBJECT_THIS_FUNC && (int)P_NEW_TARGET == OP_SPECIAL_OBJECT_NEW_TARGET && (int)P_HOME_OBJECT == OP_SPECIAL_OBJECT_HOME_OBJECT, "the wall says it with its own words");
static P_SMALL PTicket door_home(PDesk *d, PTicket function)
{
    if (door_is_made(d, function)) {
        const PTicket home = d->papers[d->known[function].paper].home;
        return home == P_NO_TICKET ? door_simple(d, P_UNDEFINED, false) : home;
    }
    if (door_code(d, function).engine)
        door_refuse(d, P_WHY("a function of the engine has no home"));
    JSObject *home = JS_VALUE_GET_OBJ(d->known[door_same(d, function)].v)->u.func.home_object;
    return home ? p_constant(d, JS_MKPTR(JS_TAG_OBJECT, home)) : door_simple(d, P_UNDEFINED, false);
}
static P_SMALL void door_set_home(PDesk *d, PTicket function, PTicket home)
{
    if (!door_is_made(d, function) || !d->papers[d->known[function].paper].b)
        door_refuse(d, P_WHY("a write to something that was there"));
    d->papers[d->known[function].paper].home = home;
}
static P_SMALL bool door_constructs(PDesk *d, PTicket function) { return door_pass(d, function) == P_SCRIPT && !door_is_made(d, function) && p_open(d, function)->is_constructor; }
static P_SMALL PName door_index(PDesk *d, int i) { return __JS_AtomFromUInt32(i); }
static P_SMALL int door_count(PDesk *d, PTicket t)
{
    if (door_pass(d, t) != P_LIST)
        door_refuse(d, P_WHY("no list"));
    return door_is_made(d, t) ? d->papers[d->known[t].paper].count : d->known[t].count;
}

/// The replay walks to each member from the first one, so there are only a few.
static P_SMALL int door_members(PDesk *d, PTicket set)
{
    if (door_pass(d, set) != P_SET || p_open(d, set)->u.map_state->record_count > 16)
        door_refuse(d, P_WHY("no set, or a large one"));
    const int count = p_open(d, set)->u.map_state->record_count;
    p_insist(d, P_MEMBERS, set, count, 0, false);
    return count;
}
static P_SMALL PTicket door_member(PDesk *d, PTicket set, int i) { return p_read(d, P_MEMBER, set, i); }

static P_SMALL PFound door_own(PDesk *d, PTicket t, PName name, PTicket *value)
{
    if (d->known[t].pass == P_LIST && name == JS_ATOM_length) {
        *value = door_number(d, door_count(d, t));
        return P_VALUE;
    }
    if (door_is_made(d, t)) {
        const PEntry *entry = p_entry(d, t, name);
        if (entry)
            *value = entry->value;
        return entry ? P_VALUE : P_NOT_THERE;
    }

    JSObject *p = p_open(d, t);
    JSProperty *pr;
    if (d->known[t].pass == P_LIST && p->fast_array && __JS_AtomIsTaggedInt(name)) {
        if (__JS_AtomToUInt32(name) >= d->known[t].count)
            return P_NOT_THERE;
        *value = p_read(d, P_ITEM, t, __JS_AtomToUInt32(name));
        return P_VALUE;
    }
    JSShapeProperty *prs = find_own_property(&pr, p, name);
    if (!prs && d->known[t].pass == P_GLOBAL && p->is_exotic)
        door_refuse(d, P_WHY("a global name that only the host may know"));
    if (!prs)
        return P_NOT_THERE;
    const ptrdiff_t place = pr - p->prop;
    if (place >= P_NOTHING)
        door_refuse(d, P_WHY("an object with very many names"));
    switch (prs->flags & JS_PROP_TMASK) {
    case JS_PROP_NORMAL: *value = p_read(d, P_LOAD, t, place); return P_VALUE;
    case JS_PROP_VARREF: *value = p_read(d, P_BOUND, t, place); return P_VALUE;
    case JS_PROP_GETSET: {
        JSObject *getter = pr->u.getset.getter;
        p_insist(d, P_GETTER, t, place, getter ? p_hold(d, JS_MKPTR(JS_TAG_OBJECT, getter)) : P_NOTHING, false);
        *value = getter ? p_constant(d, JS_MKPTR(JS_TAG_OBJECT, getter)) : door_simple(d, P_UNDEFINED, false);
        return getter ? P_GETS : P_VALUE;
    }
    default: door_refuse(d, P_WHY("a value that is made when it is read"));
    }
}
static P_SMALL PFound door_next(PDesk *d, PTicket t, int i, PName *name, PTicket *value)
{
    if (door_pass(d, t) != P_PLAIN)
        door_refuse(d, P_WHY("a copy of no plain object"));
    if (door_is_made(d, t)) {
        const PPaper *paper = &d->papers[d->known[t].paper];
        if (i == paper->count)
            return P_NOT_THERE;
        *name = d->entries[paper->at + i].name;
    } else {
        const JSShape *sh = p_open(d, t)->shape;
        if (i == sh->prop_count)
            return P_NOT_THERE;
        const JSShapeProperty *prs = &get_shape_prop((JSShape *)sh)[i];
        *name = prs->flags & JS_PROP_ENUMERABLE ? prs->atom : 0;
    }
    if (!*name)
        return P_VALUE;
    if (JS_AtomGetKind(d->ctx, *name) == JS_ATOM_KIND_PRIVATE) {
        *name = 0;
        return P_VALUE;
    }
    if (__JS_AtomIsTaggedInt(*name) || d->ctx->rt->atom_array[*name]->atom_type != JS_ATOM_TYPE_STRING || js_may_be_number(d->ctx->rt->atom_array[*name]))
        door_refuse(d, P_WHY("a name that has an order of its own"));
    return value ? door_own(d, t, *name, value) : P_VALUE;
}
static P_SMALL PTicket door_above_simple(PDesk *d, PKind kind, PName name)
{
    if ((kind != P_STRING && kind != P_NUMBER && kind != P_BOOL) || __JS_AtomIsTaggedInt(name))
        door_refuse(d, P_WHY("a name of a simple value"));
    return p_constant(d, d->ctx->class_proto[kind == P_STRING ? JS_CLASS_STRING : kind == P_NUMBER ? JS_CLASS_NUMBER : JS_CLASS_BOOLEAN]);
}
/// Something that has only two parts, in place of a prototype and of a home. It is busy all the time, so nobody gives it away.
static P_SMALL PTicket p_make_odd(PDesk *d, PPass pass, uint16_t one, uint16_t other)
{
    const PTicket t = door_make(d, pass, P_NO_TICKET);
    PPaper *paper = &d->papers[d->known[t].paper];

    paper->proto = one;
    paper->home = other;
    paper->is_busy = true;
    return t;
}
static P_SMALL PTicket door_expression(PDesk *d, PTicket pattern, PTicket bytecode) { return p_make_odd(d, P_EXPRESSION, pattern, bytecode); }
static P_SMALL PTicket door_simply(PDesk *d, PTicket function, PTicket text, int argc, const PTicket *argv)
{
    JSContext *ctx = d->ctx;
    JSValueConst given[2] = { JS_UNDEFINED, JS_UNDEFINED };

    if (argc > 2)
        door_refuse(d, P_WHY("very many arguments"));
    for (int i = 0; i < argc; i++) {
        given[i] = d->known[argv[i]].v;
        if (!d->known[argv[i]].constant || !p_is_simple(given[i]))
            door_refuse(d, P_WHY("something that is not simple"));
    }
    p_need_room_to_hold(d);
    JSValue v = JS_Call(ctx, d->known[function].v, d->known[text].v, argc, given);
    if (JS_VALUE_GET_TAG(v) != JS_TAG_OBJECT)
        return p_keep(d, v);
    const uint32_t from = d->held_count, count = JS_VALUE_GET_OBJ(v)->u.array.count;
    for (uint32_t i = 0; i < count && d->held_count < P_MOST_HELD; i++)
        d->held[d->held_count++] = js_dup(JS_VALUE_GET_OBJ(v)->u.array.u.values[i]);
    JS_FreeValue(ctx, v);
    if (d->held_count - from < count)
        door_refuse(d, P_WHY("too large"));
    const PTicket list = door_make(d, P_LIST, door_usual(d, P_LIST));
    for (uint32_t i = 0; i < count; i++)
        door_put(d, list, door_index(d, i), p_constant(d, d->held[from + i]));
    return list;
}
/// What was found last is put aside meanwhile, and nothing of it changes.
static P_SMALL PTicket door_replace(PDesk *d, PTicket function, PTicket text, PTicket what, PTicket by)
{
    JSContext *ctx = d->ctx;
    const struct { JSValue input, bytecode, assigned; } nothing = { JS_UNDEFINED, JS_UNDEFINED, JS_UNDEFINED }, found = { ctx->legacy_input, ctx->legacy_bytecode, ctx->legacy_assigned_input };
    const int start = ctx->legacy_start;

    if (!door_is_made(d, what) || d->known[what].pass != P_EXPRESSION || !d->known[text].constant || !d->known[by].constant)
        door_refuse(d, P_WHY("something else than an expression is replaced"));
    if (!d->finds)
        p_insist(d, P_FINDS, function, 0, 0, false);
    d->finds = true;
    p_need_room_to_hold(d);
    const PPaper *paper = &d->papers[d->known[what].paper];
    JSValue given[] = { js_regexp_constructor_internal(ctx, JS_UNDEFINED, js_dup(d->known[paper->proto].v), js_dup(d->known[paper->home].v)), d->known[by].v };
    _Static_assert(offsetof(JSContext, legacy_assigned_input) - offsetof(JSContext, legacy_input) == 2 * sizeof(JSValue), "they lie side by side");
    memcpy(&ctx->legacy_input, &nothing, sizeof(nothing));
    JSValue v = JS_IsException(given[0]) ? given[0] : JS_Call(ctx, d->known[function].v, d->known[text].v, 2, vc(given));
    const bool has_found = !JS_IsUndefined(ctx->legacy_bytecode);
    JS_FreeValue(ctx, ctx->legacy_input);
    JS_FreeValue(ctx, ctx->legacy_bytecode);
    memcpy(&ctx->legacy_input, &found, sizeof(found));
    ctx->legacy_start = start;
    JS_FreeValue(ctx, given[0]);
    if (has_found && !JS_IsException(v)) {
        JS_FreeValue(ctx, v);
        door_refuse(d, P_WHY("something was found"));
    }
    return p_keep(d, v);
}
static P_SMALL PTicket door_usual(PDesk *d, PPass pass) { return p_constant(d, d->ctx->class_proto[pass == P_LIST ? JS_CLASS_ARRAY : pass == P_SET ? JS_CLASS_SET_ITERATOR : JS_CLASS_OBJECT]); }
static P_SMALL void door_walks(PDesk *d)
{
    if (!d->walks)
        p_settled(d, (PLine){ P_WALKS, 1, 0, 0, 0 });
    d->walks = true;
}
static P_SMALL void door_breeds(PDesk *d)
{
    const PTicket list = p_constant(d, d->ctx->array_ctor);
    PTicket getter;

    if (d->breeds)
        return;
    door_walks(d);
    door_pass(d, list);
    if (door_own(d, list, JS_ATOM_Symbol_species, &getter) != P_GETS || door_code(d, getter).engine != P_GIVES_THIS)
        door_refuse(d, P_WHY("lists of another kind"));
    d->breeds = true;
}
static P_SMALL void door_alone(PDesk *d)
{
    if (!d->is_alone)
        p_insist(d, P_ALONE, door_function(d), 0, 0, false);
    d->is_alone = true;
}
static P_SMALL PTicket door_steps(PDesk *d, PTicket list, PEngine which) { return p_make_odd(d, P_STEPS, list, which); }
static P_SMALL PTicket door_stepped(PDesk *d, PTicket steps, PEngine *which)
{
    PPaper *paper = &d->papers[d->known[steps].paper];

    if (door_pass(d, steps) != P_STEPS || paper->home == P_NO_TICKET)
        door_refuse(d, P_WHY("something that was walked is walked again"));
    *which = paper->home;
    paper->home = P_NO_TICKET;
    return paper->proto;
}
/// The layout says which prototype it is, and the plan holds the layout.
static P_SMALL PTicket door_proto(PDesk *d, PTicket t)
{
    if (door_is_made(d, t)) {
        if (d->known[t].pass >= P_STEPS)
            door_refuse(d, P_WHY("the prototype of something that has none here"));
        return d->papers[d->known[t].paper].proto;
    }
    JSObject *proto = p_open(d, t)->shape->proto;
    return proto ? p_constant(d, JS_MKPTR(JS_TAG_OBJECT, proto)) : P_NO_TICKET;
}
static P_SMALL PTicket door_cell(PDesk *d, PTicket function, int i)
{
    if (door_is_made(d, function))
        return door_look(d, door_captured(d, function, i));
    return p_read(d, P_CELL, function, i);
}

static P_SMALL PTicket door_same(PDesk *d, PTicket t)
{
    PKnown *known = &d->known[t];
    if (known->constant)
        return t;
    if (known->paper != P_NOTHING)
        door_refuse(d, P_WHY("something new where something old is wanted"));
    if (JS_VALUE_GET_TAG(known->v) == JS_TAG_STRING_ROPE)
        door_refuse(d, P_WHY("a text in pieces"));
    p_insist(d, JS_VALUE_GET_TAG(known->v) == JS_TAG_STRING ? P_TEXT : P_SAME, t, p_hold(d, known->v), 0, false);
    known->constant = true;
    return t;
}
static P_SMALL PName door_name(PDesk *d, PTicket t)
{
    const PKnown *known = &d->known[t];
    if (!known->constant)
        door_refuse(d, P_WHY("nobody has asked which value it is"));
    if (JS_VALUE_GET_TAG(known->v) == JS_TAG_SYMBOL)
        return js_symbol_to_atom(d->ctx, known->v);
    if (JS_VALUE_GET_TAG(known->v) == JS_TAG_INT && JS_VALUE_GET_INT(known->v) >= 0)
        return __JS_AtomFromUInt32(JS_VALUE_GET_INT(known->v));
    if (JS_VALUE_GET_TAG(known->v) != JS_TAG_STRING)
        door_refuse(d, P_WHY("a key of a rare kind"));
    p_need_room_to_hold(d);
    JSAtom name = JS_ValueToAtom(d->ctx, known->v);
    if (name == JS_ATOM_NULL) {
        p_drop_exception(d->ctx);
        door_refuse(d, P_WHY("no memory"));
    }
    if (!__JS_AtomIsTaggedInt(name)) {
        p_hold(d, JS_MKPTR(JS_TAG_STRING, js_atom_string(d->ctx->rt, name)));
        JS_FreeAtom(d->ctx, name);
    }
    return name;
}
static P_SMALL PName door_word(PDesk *d, PWord word)
{
    static const JSAtom words[] = { [P_WORD_EMPTY] = JS_ATOM_empty_string, [P_WORD_LENGTH] = JS_ATOM_length, [P_WORD_PROTOTYPE] = JS_ATOM_prototype, [P_WORD_HAS_INSTANCE] = JS_ATOM_Symbol_hasInstance, [P_WORD_ITERATOR] = JS_ATOM_Symbol_iterator, [P_WORD_CONSTRUCTOR] = JS_ATOM_constructor, [P_WORD_NEXT] = JS_ATOM_next, [P_WORD_RETURN] = JS_ATOM_return, [P_WORD_BRAND] = JS_ATOM_Private_brand,
        [P_WORD_OBJECT] = JS_ATOM_object, [P_WORD_FUNCTION] = JS_ATOM_function, [P_WORD_STRING] = JS_ATOM_string, [P_WORD_NUMBER] = JS_ATOM_number, [P_WORD_BOOLEAN] = JS_ATOM_boolean,
        [P_WORD_UNDEFINED] = JS_ATOM_undefined, [P_WORD_SYMBOL] = JS_ATOM_symbol };
    return words[word];
}
static P_SMALL int32_t door_text_length(PDesk *d, PTicket t)
{
    if (!d->known[t].constant || JS_VALUE_GET_TAG(d->known[t].v) != JS_TAG_STRING)
        door_refuse(d, P_WHY("nobody has asked which text it is"));
    return JS_VALUE_GET_STRING(d->known[t].v)->len;
}

static P_SMALL bool door_compare(PDesk *d, int how, PTicket a, PTicket b)
{
    int answer;

    if (how == P_STRICT && (door_is_made(d, a) || door_is_made(d, b)))
        return a == b;
    if (d->known[a].constant && d->known[b].constant) {
        answer = p_compare(d->ctx, how, d->known[a].v, d->known[b].v);
    } else {
        const uint16_t other = p_slot_of(d, b);
        return p_question(d, P_COMPARE, a, other, how, false);
    }
    if (answer < 0)
        door_refuse(d, P_WHY("a comparison that has to convert"));
    return answer;
}
static P_SMALL PTicket door_compute(PDesk *d, int op, PTicket a, PTicket b)
{
    if (p_is_unary(op))
        b = a;
    if (d->known[a].constant && d->known[b].constant) {
        if (!p_is_simple(d->known[a].v) || !p_is_simple(d->known[b].v))
            door_refuse(d, P_WHY("an operation that has to convert"));
        p_need_room_to_hold(d);
        return p_keep(d, p_operate(d->ctx, op, d->known[a].v, d->known[b].v));
    }
    const uint16_t x = p_slot_of(d, a), y = p_slot_of(d, b);
    PTicket t = p_ticket(d, JS_UNDEFINED, -1, false);
    PLine *line = p_write(d, (PLine){ P_COMPUTE, op, x, y, p_new_slot(d, JS_UNDEFINED, t) });
    if (!p_fill_once(d, line)) {
        d->line_count--;
        door_refuse(d, P_WHY("an operation that throws or has to convert"));
    }
    d->known[t].v = d->slots[line->to];
    d->known[t].slot = line->to;
    d->known[t].is_owned = true;
    return t;
}

#include "evaluate.h"

/// Where a value comes from that leaves the plan.
static P_SMALL uint16_t p_source(PDesk *d, PTicket t) { return d->known[t].slot < 0 && d->known[t].constant ? P_FROM_HELD | p_hold(d, d->known[t].v) : p_slot_of(d, t); }

/// The passport of a plain object that was made: the engine makes one like it, with the same names in the same order.
static P_SMALL int p_model(PDesk *d, const PPaper *paper)
{
    JSContext *ctx = d->ctx;
    JSValue one = JS_NewObjectProto(ctx, paper->proto == P_NO_TICKET ? JS_NULL : d->known[paper->proto].v);
    bool is_there = !JS_IsException(one);

    for (int i = 0; is_there && i < paper->count; i++) {
        JSProperty *pr = add_property(ctx, JS_VALUE_GET_OBJ(one), d->entries[paper->at + i].name, JS_PROP_C_W_E);
        is_there = pr != NULL;
        if (pr)
            pr->u.value = JS_UNDEFINED;
    }
    if (is_there && JS_VALUE_GET_OBJ(one)->shape->is_hashed && d->passport_count < P_MOST_PASSPORTS) {
        const int i = p_passport(d, JS_VALUE_GET_OBJ(one));
        JS_FreeValue(ctx, one);
        return i;
    }
    JS_FreeValue(ctx, one);
    if (!is_there)
        p_drop_exception(ctx);
    door_refuse(d, P_WHY("a layout of its own"));
}

/// Writes the birth of something that was made, behind those of what hangs on it. These have taken room by then, so it is asked once more whether there is enough.
static P_SMALL void p_write_birth(PDesk *d, PTicket t, int depth)
{
    if (!door_is_made(d, t) || d->known[t].slot >= 0)
        return;
    PPaper *paper = &d->papers[d->known[t].paper];
    const PEntry *entries = &d->entries[paper->at];
    const bool is_list = d->known[t].pass == P_LIST;
    if (paper->is_busy || paper->b)
        door_refuse(d, paper->b ? P_WHY("a new function is given away") : P_WHY("a ring is given away"));
    if (depth == P_MOST_DEPTH || d->source_count + paper->count > P_MOST_SOURCES || ((!is_list || paper->is_frozen) && paper->count >= P_MOST_COMPARED_NAMES))
        door_refuse(d, P_WHY("too large"));
    paper->is_busy = true;
    for (int i = 0; i < paper->count; i++)
        p_write_birth(d, entries[i].value, depth + 1);
    if (d->source_count + paper->count > P_MOST_SOURCES)
        door_refuse(d, P_WHY("too large"));
    const int from = d->source_count;
    d->source_count += paper->count;
    for (int i = 0; i < paper->count; i++)
        d->sources[from + i] = p_source(d, entries[i].value);
    const uint16_t like = is_list ? paper->count : p_model(d, paper), to = p_new_slot(d, JS_UNDEFINED, t);
    d->known[t].slot = to;
    d->known[t].is_owned = true;
    p_write(d, (PLine){ is_list ? P_BEAR_LIST : P_BEAR_OBJECT, paper->is_frozen, like, from, to });
}

/// The end of a plan: births, who takes what the slots own, and what the function gives back.
static P_SMALL void p_write_end(PDesk *d, PTicket given)
{
    p_write_birth(d, given, 0);
    uint16_t last = p_source(d, given);
    const int count = d->line_count;
    for (int i = d->source_count; i >= 0; i--) {
        uint16_t *source = i == d->source_count ? &last : &d->sources[i];
        PKnown *known = *source & P_FROM_HELD ? NULL : &d->known[d->ticket_of[*source]];
        if (known && known->is_owned && !known->is_taken) {
            known->is_taken = true;
            *source |= P_TAKES;
        }
    }
    for (int i = 0; i < count; i++)
        if (d->lines[i].op == P_COMPUTE && !d->known[d->ticket_of[d->lines[i].to]].is_taken)
            p_write(d, (PLine){ P_DROP, 0, d->lines[i].to, 0, 0 });
    p_write(d, (PLine){ P_GIVE, 0, last, 0, 0 });
}

static P_SMALL PDesk *p_new_desk(JSRuntime *rt)
{
    const JSMallocState *has = &rt->malloc_state;
    return has->malloc_limit && has->malloc_size + sizeof(PDesk) > has->malloc_limit ? NULL : rt->mf.js_malloc(has->opaque, sizeof(PDesk));
}

/// Runs a function on paper. The steps are taken off the counter of interrupts, as those of a function are, so that a time limit is asked as often as without plans. NULL if it gets no plan for this call, and `why` says for what reason.
static P_SMALL PPlan *p_rehearse(JSContext *ctx, JSValue function, JSValueConst this_obj, int argc, JSValueConst *argv, const char **why)
{
    JSRuntime *rt = ctx->rt;
    PDesk *d = rt->plans->desk ? rt->plans->desk : p_new_desk(rt);
    PPlan *volatile plan = NULL;

    *why = P_WHY("no memory");
    if (!d)
        return NULL;
    if (js_check_stack_overflow(rt, P_STACK)) {
        rt->plans->desk = d;
        return NULL;
    }
    rt->plans->desk = NULL;
    d->ctx = ctx;
    d->b = JS_VALUE_GET_OBJ(function)->u.func.function_bytecode;
    d->argc = argc;
    d->steps = d->known_count = d->slot_count = d->line_count = d->settled_count = d->held_count = d->passport_count = d->paper_count = d->entry_count = d->source_count = d->box_count = d->depth = 0;
    d->walks = d->breeds = d->is_alone = d->finds = false;
    d->why = P_WHY("no memory");
    memset(d->heads, 0xff, sizeof(d->heads));
    memset(d->constants, 0xff, sizeof(d->constants));
    if (!setjmp(d->out)) {
        if (argc > P_MOST_SLOTS / 2)
            door_refuse(d, P_WHY("very many arguments"));
        for (int i = 0; i < argc + 2; i++) {
            JSValue v = i == 0 ? function : unsafe_unconst(i == 1 ? this_obj : argv[i - 2]);
            if (!p_is_value(v))
                door_refuse(d, P_WHY("an argument that is no value"));
            p_ticket(d, v, p_new_slot(d, v, i), false);
        }
        p_write_end(d, ev_begin(d));
        plan = p_new_plan(rt, argc, d->slot_count, d->held, d->held_count, d->passports, d->passport_count, d->lines, d->line_count, d->settled, d->settled_count, d->sources, d->source_count);
    }
    for (int i = 0; i < d->line_count; i++)
        if (d->lines[i].op == P_COMPUTE)
            JS_FreeValue(ctx, d->slots[d->lines[i].to]);
    for (int i = 0; i < d->held_count; i++)
        JS_FreeValue(ctx, d->held[i]);
    for (int i = 0; i < d->passport_count; i++)
        js_free_shape(rt, d->passports[i].shape);
    ctx->interrupt_counter -= d->steps;
    *why = d->why;
    rt->plans->desk = d;
    return plan;
}
