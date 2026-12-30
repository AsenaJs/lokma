/// The words that the evaluator and the wall in front of it have in common. Nothing of the engine is in here.
#ifndef PLANS_WORDS_H
#define PLANS_WORDS_H
#include <stdbool.h>
#include <stdint.h>

/// Everything but the replay runs seldom and is built small. Why a function gets no plan is only a text where a test counts what happens.
#define P_SMALL __attribute__((minsize, noinline))
#ifdef P_COUNTS
#define P_WHY(text) text
#else
#define P_WHY(text) ""
#endif

/// What kind a value is. Nobody looks into an odd one: a large integer, the object that looks like nothing, a variable that is not there yet.
typedef enum PKind { P_ODD, P_OBJECT, P_STRING, P_NUMBER, P_BOOL, P_UNDEFINED, P_NULL, P_SYMBOL } PKind;
/// `===`, and the values that count as one for `includes`. All other comparisons have their opcode.
typedef enum PCompare { P_STRICT = 256 } PCompare;
#endif
