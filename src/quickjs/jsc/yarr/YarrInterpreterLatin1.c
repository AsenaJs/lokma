/// Yarr's matcher for texts with one byte a letter; instantiates YarrInterpreterMatch.h (after yarr/YarrInterpreter.cpp, two-clause BSD).
#define CharType uint8_t
#define YarrInterpreter_matchBody YarrInterpreter_matchBody8
#include "YarrInterpreterMatch.h"
