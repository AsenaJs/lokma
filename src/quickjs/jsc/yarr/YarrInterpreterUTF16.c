/// Yarr's matcher for texts with two bytes a letter; instantiates YarrInterpreterMatch.h (after yarr/YarrInterpreter.cpp, two-clause BSD).
#define CharType uint16_t
#define YarrInterpreter_matchBody YarrInterpreter_matchBody16
#include "YarrInterpreterMatch.h"
