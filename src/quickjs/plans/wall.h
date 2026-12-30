/// The wall in front of the evaluator: all that it can ask, and nothing else. It never gets a value that was there before the call, only a ticket for it, and
/// each of these functions first writes a line into the plan and then answers by running that line, with the code of the replay. So there is no fact
/// without a question, and "it is no list" is an answer that has a line like "it is one".
///
/// evaluate.h includes only this file. That it needs no more is not a promise but a test: `tests/plans_wall.c` compiles it without the engine.
#ifndef PLANS_WALL_H
#define PLANS_WALL_H
#include "words.h"

#ifndef PLANS_DOOR
#define PLANS_DOOR static
#endif

typedef struct PDesk PDesk;
typedef uint16_t PTicket;
/// The number of a name (JSAtom).
typedef uint32_t PName;
enum { P_NO_TICKET = 0xffff };

/// The only objects that anybody looks into: a plain one, a list without holes, a function of a script, a function of the engine, a set, the object that has the global names, and what texts, numbers, true and false have as their prototype.
/// The last two are only made, and have no names that anybody could ask for: what `list.entries()` gives, and a regular expression.
typedef enum PPass { P_PLAIN, P_LIST, P_SCRIPT, P_ENGINE, P_SET, P_GLOBAL, P_ABOVE_SIMPLE, P_STEPS, P_EXPRESSION } PPass;
typedef enum PFound { P_NOT_THERE, P_VALUE, P_GETS } PFound;
/// Functions of the engine that the evaluator knows, or P_NO_ENGINE.
typedef enum PEngine { P_NO_ENGINE, P_HAS_INSTANCE, P_CALLS, P_APPLIES, P_HAS_OWN_PROPERTY, P_HAS_OWN, P_PROTOTYPE_OF, P_IS_LIST, P_KEYS, P_VALUES, P_ENTRIES, P_ASSIGNS,
    P_WALKS_KEYS, P_WALKS_VALUES, P_WALKS_ENTRIES, P_PUSHES, P_JOINS, P_MAPS, P_FLAT_MAPS, P_FILTERS, P_SOME, P_EVERY, P_FOR_EACH, P_REDUCES, P_GIVES_THIS, P_REPLACES, P_WALKS_SET, P_STEPS_OF_SET, P_FREEZES, P_SIMPLY } PEngine;
/// What a function can know of its own call, by the numbers of the bytecode.
typedef enum PSpecial { P_THIS_FUNCTION = 2, P_NEW_TARGET, P_HOME_OBJECT } PSpecial;
/// Names that the language itself asks for.
typedef enum PWord { P_WORD_EMPTY, P_WORD_LENGTH, P_WORD_PROTOTYPE, P_WORD_HAS_INSTANCE, P_WORD_ITERATOR, P_WORD_CONSTRUCTOR, P_WORD_NEXT, P_WORD_RETURN, P_WORD_BRAND,
    P_WORD_OBJECT, P_WORD_FUNCTION, P_WORD_STRING, P_WORD_NUMBER, P_WORD_BOOLEAN, P_WORD_UNDEFINED, P_WORD_SYMBOL } PWord;

typedef struct PCode {
    const uint8_t *code;
    /// Whose code it is, for the doors that want to know it.
    const void *of;
    int arg_count, var_count, stack_size, captured_count;
    bool is_strict, is_derived;
    /// Which one it is if it is no function of a script. It has no code then, and neither has one that was never called and whose body nobody has read out of its image yet. That one can be made, but not be called.
    PEngine engine;
} PCode;
/// A captured variable of a function that the call makes.
typedef uint16_t PBox;
enum { P_NO_BOX = 0xffff };
/// Where a new function finds a variable: with a number of the frame that makes it, or of the function that runs there.
typedef enum PCaptured { P_OF_LOCAL, P_OF_ARGUMENT, P_OF_FUNCTION } PCaptured;

/// Ends the rehearsal: the function gets no plan for this call.
PLANS_DOOR _Noreturn void door_refuse(PDesk *d, const char *why);
/// One more operation is done.
PLANS_DOOR void door_step(PDesk *d);

/// One more call inside of the call, and its end. Too many refuse.
PLANS_DOOR void door_enter(PDesk *d);
PLANS_DOOR void door_leave(PDesk *d);

/// The bytecode of a function, and asks that it is the same in every call. Refuses everything but an ordinary function of a script and the functions of the engine in PEngine, both of this realm.
PLANS_DOOR PCode door_code(PDesk *d, PTicket function);
PLANS_DOOR PTicket door_function(PDesk *d);
PLANS_DOOR PTicket door_this(PDesk *d);
PLANS_DOOR int door_argument_count(PDesk *d);
PLANS_DOOR PTicket door_argument(PDesk *d, int i);
/// What stands in the program is the same in every call.
PLANS_DOOR PTicket door_number(PDesk *d, int32_t n);
PLANS_DOOR PTicket door_simple(PDesk *d, PKind kind, bool truth);
PLANS_DOOR PTicket door_text(PDesk *d, PName name);
/// The text ",".
PLANS_DOOR PTicket door_comma(PDesk *d);
PLANS_DOOR PTicket door_constant(PDesk *d, const PCode *in, uint32_t i);
/// The object that has the global names, or the one that has those of `let` and `class`.
PLANS_DOOR PTicket door_globals(PDesk *d, bool declared);
/// The prototype that a plain object or a list is born with, and what walks a set.
PLANS_DOOR PTicket door_usual(PDesk *d, PPass pass);
/// Where the names of a simple value are looked for.
PLANS_DOOR PTicket door_above_simple(PDesk *d, PKind kind, PName name);

/// What the call makes itself, P_PLAIN or P_LIST. It lies on paper until the function is through, and nobody else can know it. All the questions below take its ticket too: their answers are
/// known then, and no line is written.
PLANS_DOOR PTicket door_make(PDesk *d, PPass pass, PTicket proto);
PLANS_DOOR bool door_is_made(PDesk *d, PTicket t);
/// Gives something that was made a value, over the one that has this name or behind all others. The names of a list are the numbers of its elements.
PLANS_DOOR void door_put(PDesk *d, PTicket made, PName name, PTicket value);
/// Asks whether something takes values: that it was made, and is not frozen.
PLANS_DOOR void door_takes(PDesk *d, PTicket made);

/// Freezes a plain object or a list that was made. Nobody can give it a value any more.
PLANS_DOOR void door_freeze(PDesk *d, PTicket made);

/// The function that is constant `i` of the one that runs. It has no captured variables before each of them has got its box, in their order.
PLANS_DOOR PTicket door_close(PDesk *d, const PCode *in, uint32_t i);
PLANS_DOOR PCaptured door_captures(PDesk *d, PTicket made, int i, int *place);
PLANS_DOOR void door_capture(PDesk *d, PTicket made, PBox box);
/// A variable that several functions share. P_NO_TICKET is its value as long as it is not there.
PLANS_DOOR PBox door_box(PDesk *d, PTicket value);
PLANS_DOOR PTicket door_look(PDesk *d, PBox box);
PLANS_DOOR void door_write(PDesk *d, PBox box, PTicket value);
/// The box of captured variable `i`, to hand it on. That of a function that was there can only be read.
PLANS_DOOR PBox door_captured(PDesk *d, PTicket function, int i);
/// The object that a method stands in, or `undefined`.
PLANS_DOOR PTicket door_home(PDesk *d, PTicket function);
PLANS_DOOR void door_set_home(PDesk *d, PTicket function, PTicket home);
/// Whether `new` can be said to it.
PLANS_DOOR bool door_constructs(PDesk *d, PTicket function);

/// Never P_ODD: whatever is odd refuses here.
PLANS_DOOR PKind door_kind(PDesk *d, PTicket t);
PLANS_DOOR bool door_truth(PDesk *d, PTicket t);
/// Asks for layout, class and flags at once, for a list also how many elements it has. Everything that is not in PPass refuses here.
PLANS_DOOR PPass door_pass(PDesk *d, PTicket t);
/// The property of an object itself. Needs its passport, like the two that follow. The object of the global names may have some that only the host knows, so there a name that is not found refuses. Whether it
/// has a name is asked of the host first, so nobody may ask that here (P_GLOBAL).
PLANS_DOOR PFound door_own(PDesk *d, PTicket t, PName name, PTicket *value);
/// How many elements a list has.
PLANS_DOOR int door_count(PDesk *d, PTicket t);
/// How many members a set has that was there, and one of them.
PLANS_DOOR int door_members(PDesk *d, PTicket set);
PLANS_DOOR PTicket door_member(PDesk *d, PTicket set, int i);
PLANS_DOOR PName door_index(PDesk *d, int i);
/// What a copy of an object takes: property `i`, in their order. P_NOT_THERE behind the last one, and a name of 0 where there is nothing to take. Refuses what has an order of its own. Without `value` nobody wants to know what is in it.
PLANS_DOOR PFound door_next(PDesk *d, PTicket t, int i, PName *name, PTicket *value);
/// Asks that lists are walked in the way that the language describes, as long as they have no iterator of their own.
PLANS_DOOR void door_walks(PDesk *d);
/// Asks that a list which the engine makes out of another one is an ordinary one, as long as that has the usual prototype and no `constructor` of its own.
PLANS_DOOR void door_breeds(PDesk *d);
/// Asks that no list is being joined around the call.
PLANS_DOOR void door_alone(PDesk *d);
/// Something that walks a list later, and the list that it walks. It can be walked once, and that is all that it can be used for. `which` is one of P_WALKS_KEYS and the two that follow.
PLANS_DOOR PTicket door_steps(PDesk *d, PTicket list, PEngine which);
PLANS_DOOR PTicket door_stepped(PDesk *d, PTicket steps, PEngine *which);
/// A regular expression that stands in the program.
PLANS_DOOR PTicket door_expression(PDesk *d, PTicket pattern, PTicket bytecode);
/// Calls a function of the engine that does nothing but give a value for simple values. All of them have to be the same in every call (door_same), so what comes out is a constant, or a new list of constants.
PLANS_DOOR PTicket door_simply(PDesk *d, PTicket function, PTicket text, int argc, const PTicket *argv);
/// `text.replace(what, by)` by the function of the engine itself. All texts have to be the same in every call (door_same), so what comes out is a constant. `what` may be a regular expression, but only
/// if it finds nothing: the engine remembers what was found.
PLANS_DOOR PTicket door_replace(PDesk *d, PTicket function, PTicket text, PTicket what, PTicket by);
/// P_NO_TICKET at the end of the chain.
PLANS_DOOR PTicket door_proto(PDesk *d, PTicket t);
/// The value of captured variable `i`.
PLANS_DOOR PTicket door_cell(PDesk *d, PTicket function, int i);
/// Asks that this is the same value or the same text in every call. Only what comes back from here can be a name.
PLANS_DOOR PTicket door_same(PDesk *d, PTicket t);
PLANS_DOOR PName door_name(PDesk *d, PTicket t);
PLANS_DOOR PName door_word(PDesk *d, PWord word);
PLANS_DOOR int32_t door_text_length(PDesk *d, PTicket t);

/// `how` is P_STRICT or an opcode.
PLANS_DOOR bool door_compare(PDesk *d, int how, PTicket a, PTicket b);
/// An operation on simple values. The other operand of one with a single one does not matter.
PLANS_DOOR PTicket door_compute(PDesk *d, int op, PTicket a, PTicket b);
#endif
