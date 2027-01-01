/// What the two halves of Yarr's interpreter share; nobody else includes it. After yarr/YarrInterpreter.h and yarr/YarrInterpreter.cpp (BSD, two clauses; Copyright (C) 2009-2025 Apple Inc.,
/// Copyright (C) 2010 Peter Varga, University of Szeged).
#ifndef LOKMA_YARR_INTERPRETER_H
#define LOKMA_YARR_INTERPRETER_H
#include "YarrInternal.h"

/// ByteTerm::Type. The four kinds of a letter stand in the order of QuantifierType behind Once, first forwards and then backwards.
#define FOR_EACH_BYTE_TERM_TYPE(X) \
    X(BodyAlternativeBegin) X(BodyAlternativeDisjunction) X(BodyAlternativeEnd) X(AlternativeBegin) X(AlternativeDisjunction) X(AlternativeEnd) X(SubpatternBegin) X(SubpatternEnd) \
    X(AssertionBOL) X(AssertionEOL) X(AssertionBOI) X(AssertionEOI) X(AssertionWordBoundary) \
    X(PatternCharacterOnce) X(PatternCharacterFixed) X(PatternCharacterGreedy) X(PatternCharacterNonGreedy) \
    X(PatternCharacterOnceBackward) X(PatternCharacterFixedBackward) X(PatternCharacterGreedyBackward) X(PatternCharacterNonGreedyBackward) \
    X(PatternCasedCharacterOnce) X(PatternCasedCharacterFixed) X(PatternCasedCharacterGreedy) X(PatternCasedCharacterNonGreedy) \
    X(PatternCasedCharacterOnceBackward) X(PatternCasedCharacterFixedBackward) X(PatternCasedCharacterGreedyBackward) X(PatternCasedCharacterNonGreedyBackward) \
    X(CharacterClass) X(CharacterClassBackward) X(BackReference) X(BackReferenceBackward) X(ParenthesesSubpattern) X(ParenthesesSubpatternOnceBegin) X(ParenthesesSubpatternOnceEnd) \
    X(ParenthesesSubpatternTerminalBegin) X(ParenthesesSubpatternTerminalEnd) X(ParentheticalAssertionBegin) X(ParentheticalAssertionEnd) X(CheckInput) X(DotStarEnclosure)
typedef enum ByteTermType {
#define X(name) ByteTerm_##name,
    FOR_EACH_BYTE_TERM_TYPE(X)
#undef X
    numberOfTermTypes
} ByteTermType;

typedef struct ByteDisjunction ByteDisjunction;
typedef struct ByteTerm {
    union {
        struct {
            union {
                uint32_t patternCharacter;
                struct { uint32_t lo, hi; } casedCharacter;
                const CharacterClass *characterClass;
                struct { uint32_t subpatternId, duplicateNamedGroupId; } parenIds;
                struct { uint32_t firstSubpatternId, lastSubpatternId; } assertionIds;
            };
            union { ByteDisjunction *parenthesesDisjunction; uint32_t parenthesesWidth; };
            uint32_t quantityMinCount, quantityMaxCount;
        } atom;
        struct { int32_t next, end; bool onceThrough; } alternative;
        struct { bool bol, eol; } anchors;
        uint32_t checkInputCount;
    };
    uint32_t frameLocation, inputPosition;
    uint8_t type, quantityType, matchDirection, parentMatchDirection, flags;
    bool capture, invert, withOptionalLineTerminator;
} ByteTerm;
_Static_assert(sizeof(ByteTerm) == 40, "one term");

/// `duplicateNamedGroups`: the numbers of the names that several groups have and one inside of this disjunction has. JavaScriptCore collects them into a set at each turn of the parentheses.
struct ByteDisjunction { ByteTerm *terms; const uint32_t *duplicateNamedGroups; uint32_t numberOfTerms, numSubpatterns, frameSize, numDuplicateNamedGroups; };

/// One block of memory with everything that a match reads, also the classes: the tree and its arena are gone by then.
struct BytecodePattern {
    size_t size;
    const ByteDisjunction *body;
    const CharacterClass *newlineCharacterClass, *wordcharCharacterClass, *ignoreCaseWordcharCharacterClass;
    uint8_t flags;
    uint32_t endAnchoredFixedSize, offsetVectorBaseForNamedCaptures, offsetsSize;
};

/// The words of a frame. BackTrackInfoParentheses is the interpreter's own and fits into what the tree reserves for the compiler's.
typedef struct BackTrackInfoPatternCharacter { uintptr_t begin, matchAmount; } BackTrackInfoPatternCharacter;
typedef struct BackTrackInfoCharacterClass { uintptr_t begin, matchAmount; } BackTrackInfoCharacterClass;
typedef struct BackTrackInfoBackReference { uintptr_t begin, matchAmount, backReferenceSize; } BackTrackInfoBackReference;
typedef struct BackTrackInfoAlternative { uintptr_t offset; } BackTrackInfoAlternative;
typedef struct BackTrackInfoParentheticalAssertion { uint32_t begin, poolMark; } BackTrackInfoParentheticalAssertion;
typedef struct BackTrackInfoParenthesesOnce { uintptr_t begin, returnAddress; } BackTrackInfoParenthesesOnce;
typedef struct BackTrackInfoParenthesesTerminal { uintptr_t begin; uint32_t entryPosition, poolMark; } BackTrackInfoParenthesesTerminal;
typedef struct BackTrackInfoParentheses { uintptr_t begin, matchAmount; struct ParenthesesDisjunctionContext *lastContext; } BackTrackInfoParentheses;
#define YARR_WORDS(name) _Static_assert(sizeof(BackTrackInfo##name) == YarrStackSpaceForBackTrackInfo##name * sizeof(uintptr_t), #name)
YARR_WORDS(PatternCharacter); YARR_WORDS(CharacterClass); YARR_WORDS(BackReference); YARR_WORDS(Alternative); YARR_WORDS(ParentheticalAssertion); YARR_WORDS(ParenthesesOnce);
YARR_WORDS(ParenthesesTerminal);
#undef YARR_WORDS
_Static_assert(sizeof(BackTrackInfoParentheses) <= YarrStackSpaceForBackTrackInfoParentheses * sizeof(uintptr_t), "Parentheses");
#define notFound UINTPTR_MAX

/// BumpPointerPool: memory that is given back in the opposite order. The first pool lies in the frame of Yarr_interpretWith(), further ones are made when it is full and kept until the match ends.
typedef struct BumpPointerPool { char *current, *start, *end; struct BumpPointerPool *next, *previous; uint32_t baseMark; } BumpPointerPool;
/// Options::maxRegExpStackSize(), and the size of a pool unless one frame needs more.
enum { maxRegExpStackSize = 128 << 20, minimumBumpPoolSize = 4096 };

typedef struct DisjunctionContext { int32_t term; uint32_t matchBegin, matchEnd; uintptr_t frame[]; } DisjunctionContext;
/// One turn of repeated parentheses: what its groups were before, then its own DisjunctionContext.
typedef struct ParenthesesDisjunctionContext { struct ParenthesesDisjunctionContext *next; DisjunctionContext *disjunctionContext; uint32_t subpatternAndGroupIdBackup[]; } ParenthesesDisjunctionContext;

/// `stopped`: NoMatch, or why the match will have no answer. Whoever finds it out sets it and lets its own term end in any way that is safe; the next poll returns it, and at the end it counts more than
/// a result.
typedef struct YarrInterpreter {
    const BytecodePattern *pattern;
    uint32_t *output;
    const void *input;
    uint32_t pos, length, startOffset;
    int32_t stepsUntilPoll;
    uint32_t remainingMatchCount;
    bool decodeSurrogatePairs, isEitherUnicodeCompilation;
    int8_t stopped;
    BumpPointerPool *allocatorPool;
    size_t remainingCapacity;
    const char *stackLimit;
    VM *vm;
} YarrInterpreter;

/// Asks whether the match may go on; false: `stopped` is set.
bool YarrInterpreter_poll(YarrInterpreter *self);
void *YarrInterpreter_allocate(YarrInterpreter *self, size_t size);
void YarrInterpreter_free(YarrInterpreter *self, void *position);
void YarrInterpreter_rewind(YarrInterpreter *self, uint32_t mark);
bool Yarr_testCharacterClass(const CharacterClass *characterClass, uint32_t ch);
JSRegExpResult YarrInterpreter_matchBody8(YarrInterpreter *self, DisjunctionContext *context), YarrInterpreter_matchBody16(YarrInterpreter *self, DisjunctionContext *context);
#endif
