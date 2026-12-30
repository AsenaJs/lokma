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

/// The only objects that anybody looks into: a plain one, a list without holes, a function of a script, a function of the engine.
typedef enum PPass { P_PLAIN, P_LIST, P_SCRIPT, P_ENGINE } PPass;
typedef enum PFound { P_NOT_THERE, P_VALUE, P_GETS } PFound;
/// Functions of the engine that the evaluator knows.
typedef enum PEngine { P_HAS_INSTANCE } PEngine;
/// Names that the language itself asks for.
typedef enum PWord { P_WORD_EMPTY, P_WORD_LENGTH, P_WORD_PROTOTYPE, P_WORD_HAS_INSTANCE, P_WORD_ITERATOR,
    P_WORD_OBJECT, P_WORD_FUNCTION, P_WORD_STRING, P_WORD_NUMBER, P_WORD_BOOLEAN, P_WORD_UNDEFINED, P_WORD_SYMBOL } PWord;

typedef struct PCode {
    const uint8_t *code;
    int length, arg_count, var_count, stack_size;
    bool is_strict;
} PCode;

/// Ends the rehearsal: the function gets no plan for this call.
PLANS_DOOR _Noreturn void door_refuse(PDesk *d, const char *why);
/// One more operation is done.
PLANS_DOOR void door_step(PDesk *d);

PLANS_DOOR PCode door_own_code(PDesk *d);
PLANS_DOOR PTicket door_function(PDesk *d);
PLANS_DOOR PTicket door_this(PDesk *d);
PLANS_DOOR int door_argument_count(PDesk *d);
/// `undefined` if fewer were given.
PLANS_DOOR PTicket door_argument(PDesk *d, int i);
/// What stands in the program is the same in every call.
PLANS_DOOR PTicket door_number(PDesk *d, int32_t n);
PLANS_DOOR PTicket door_simple(PDesk *d, PKind kind, bool truth);
PLANS_DOOR PTicket door_text(PDesk *d, PName name);
PLANS_DOOR PTicket door_constant(PDesk *d, uint32_t i);
/// The object that has the global names, or the one that has those of `let` and `class`.
PLANS_DOOR PTicket door_globals(PDesk *d, bool declared);
/// The prototype that a plain object or a list is born with.
PLANS_DOOR PTicket door_usual(PDesk *d, PPass pass);

/// What the call makes itself, P_PLAIN or P_LIST. It lies on paper until the function is through, and nobody else can know it. All the questions below take its ticket too: their answers are
/// known then, and no line is written.
PLANS_DOOR PTicket door_make(PDesk *d, PPass pass, PTicket proto);
PLANS_DOOR bool door_is_made(PDesk *d, PTicket t);
/// Gives something that was made a value, over the one that has this name or behind all others. The names of a list are the numbers of its elements.
PLANS_DOOR void door_put(PDesk *d, PTicket made, PName name, PTicket value);

/// Never P_ODD: whatever is odd refuses here.
PLANS_DOOR PKind door_kind(PDesk *d, PTicket t);
PLANS_DOOR bool door_truth(PDesk *d, PTicket t);
/// Asks for layout, class and flags at once, for a list also how many elements it has. Everything that is not in PPass refuses here.
PLANS_DOOR PPass door_pass(PDesk *d, PTicket t);
/// The property of an object itself. Needs its passport, like the two that follow.
PLANS_DOOR PFound door_own(PDesk *d, PTicket t, PName name, PTicket *value);
/// How many elements a list has.
PLANS_DOOR int door_count(PDesk *d, PTicket t);
PLANS_DOOR PName door_index(PDesk *d, int i);
/// What a copy of an object takes: property `i`, in their order. P_NOT_THERE behind the last one, and a name of 0 where there is nothing to take. Refuses what has an order of its own.
PLANS_DOOR PFound door_next(PDesk *d, PTicket t, int i, PName *name, PTicket *value);
/// Asks that lists are walked in the way that the language describes, as long as they have no iterator of their own.
PLANS_DOOR void door_walks(PDesk *d);
/// P_NO_TICKET at the end of the chain.
PLANS_DOOR PTicket door_proto(PDesk *d, PTicket t);
PLANS_DOOR bool door_is_engine(PDesk *d, PTicket t, PEngine which);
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
