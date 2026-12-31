/// What the files of Yarr's parser share; nobody else includes it. After yarr/YarrParser.h, yarr/YarrPattern.cpp, yarr/YarrUnicodeProperties.h and yarr/YarrCanonicalize.h (BSD, two clauses).
#ifndef LOKMA_YARR_INTERNAL_H
#define LOKMA_YARR_INTERNAL_H
#include "yarr.h"

enum { UCHAR_MAX_VALUE = 0x10ffff };

/// The four fixed classes; from BaseUnicodePropertyID on: binary properties, general categories, scripts, script extensions, properties of texts, in the order of YarrTables.c.
typedef enum BuiltInCharacterClassID { DigitClassID, SpaceClassID, WordClassID, DotClassID, BaseUnicodePropertyID } BuiltInCharacterClassID;
enum { NoCharacterClassID = 0xffffffff };
typedef enum CharacterClassSetOp { SetOp_Default, SetOp_Union, SetOp_Intersection, SetOp_Subtraction } CharacterClassSetOp;

typedef struct YarrBinaryProperty { uint32_t categories, exceptions; } YarrBinaryProperty;
typedef struct YarrSequenceProperty { uint16_t texts, letters, count; } YarrSequenceProperty;
extern const uint8_t yarrGeneralCategoryRuns[], yarrScriptRuns[], yarrScriptExtensionRuns[], yarrScriptExtensionLists[], yarrBinaryPropertyRuns[], yarrSequencePropertyRuns[];
extern const uint32_t yarrSizeOfGeneralCategoryRuns, yarrSizeOfScriptRuns, yarrSizeOfScriptExtensionRuns;
extern const uint32_t yarrGeneralCategoryMasks[], yarrCommonEmojiLetters[128];
extern const uint16_t yarrScriptExtensionListStarts[];
extern const char yarrGeneralCategoryNames[], yarrScriptNames[], yarrBinaryPropertyNames[], yarrSequencePropertyNames[];
extern const YarrBinaryProperty yarrBinaryProperties[];
extern const YarrSequenceProperty yarrSequenceProperties[];
extern const uint32_t yarrNumberOfBinaryProperties, yarrNumberOfGeneralCategories, yarrNumberOfScripts, yarrNumberOfSequenceProperties;

/// unicodeMatchPropertyValue() and unicodeMatchProperty(). NoCharacterClassID: no such property.
uint32_t Yarr_unicodeMatchPropertyValue(const char *name, const char *value);
uint32_t Yarr_unicodeMatchProperty(const char *value, YarrCompileMode mode);
bool Yarr_characterClassMayContainStrings(uint32_t classID);
CharacterClass *Yarr_createUnicodeCharacterClassFor(Arena *arena, uint32_t classID);
/// One letter, without making a class. `property`: a name in yarrBinaryPropertyNames.
bool Yarr_hasBinaryProperty(uint32_t ch, const char *property);

typedef struct CharacterClassConstructor {
    Arena *arena;
    bool isCaseInsensitive, anyCharacter, mayContainStrings, invertedStrings;
    uint8_t setOp, compileMode;
    YarrTextVector strings;
    CharacterVector matches8, matches32;
    CharacterRangeVector ranges8, ranges32;
} CharacterClassConstructor;
void CharacterClassConstructor_init(CharacterClassConstructor *c, Arena *arena, bool isCaseInsensitive, YarrCompileMode mode);
void CharacterClassConstructor_reset(CharacterClassConstructor *c);
void CharacterClassConstructor_append(CharacterClassConstructor *c, const CharacterClass *other);
void CharacterClassConstructor_appendInverted(CharacterClassConstructor *c, const CharacterClass *other);
void CharacterClassConstructor_putChar(CharacterClassConstructor *c, uint32_t ch);
void CharacterClassConstructor_putRange(CharacterClassConstructor *c, uint32_t lo, uint32_t hi);
void CharacterClassConstructor_putUCS2IgnoreCase(CharacterClassConstructor *c, uint32_t ch, const CanonicalizationRange *info);
void CharacterClassConstructor_putUnicodeIgnoreCase(CharacterClassConstructor *c, uint32_t ch, const CanonicalizationRange *info);
void CharacterClassConstructor_putUnicodeIgnoreCaseClass(CharacterClassConstructor *c, const CharacterClass *other);
/// Sorts `strings`.
void CharacterClassConstructor_atomClassStringDisjunction(CharacterClassConstructor *c, YarrTextVector *strings);
void CharacterClassConstructor_invertMatches(CharacterClassConstructor *c);
void CharacterClassConstructor_performSetOpWith(CharacterClassConstructor *c, const CharacterClassConstructor *rhs);
CharacterClass *CharacterClassConstructor_charClass(CharacterClassConstructor *c);
CharacterClass *Yarr_invertedCharacterClass(Arena *arena, const CharacterClass *characterClass, YarrCompileMode mode);

/// The parser's delegate. The syntax checker is the parser without one.
typedef struct YarrPatternConstructor YarrPatternConstructor;
void YarrPatternConstructor_assertionBOL(YarrPatternConstructor *p);
void YarrPatternConstructor_assertionEOL(YarrPatternConstructor *p);
void YarrPatternConstructor_assertionBOI(YarrPatternConstructor *p);
void YarrPatternConstructor_assertionEOI(YarrPatternConstructor *p, bool withOptionalLineTerminator);
void YarrPatternConstructor_assertionWordBoundary(YarrPatternConstructor *p, bool invert);
void YarrPatternConstructor_atomPatternCharacter(YarrPatternConstructor *p, uint32_t ch);
void YarrPatternConstructor_atomBuiltInCharacterClass(YarrPatternConstructor *p, uint32_t classID, bool invert);
void YarrPatternConstructor_atomCharacterClassBegin(YarrPatternConstructor *p, bool invert);
void YarrPatternConstructor_atomCharacterClassAtom(YarrPatternConstructor *p, uint32_t ch);
void YarrPatternConstructor_atomCharacterClassRange(YarrPatternConstructor *p, uint32_t begin, uint32_t end);
void YarrPatternConstructor_atomCharacterClassBuiltIn(YarrPatternConstructor *p, uint32_t classID, bool invert);
void YarrPatternConstructor_atomClassStringDisjunction(YarrPatternConstructor *p, YarrTextVector *strings);
void YarrPatternConstructor_atomCharacterClassSetOp(YarrPatternConstructor *p, CharacterClassSetOp setOp);
void YarrPatternConstructor_atomCharacterClassPushNested(YarrPatternConstructor *p, bool invert);
void YarrPatternConstructor_atomCharacterClassPopNested(YarrPatternConstructor *p, bool invert);
void YarrPatternConstructor_atomCharacterClassEnd(YarrPatternConstructor *p);
/// `name`: the number of the group's name plus one, or 0.
void YarrPatternConstructor_atomParenthesesSubpatternBegin(YarrPatternConstructor *p, bool capture, uint32_t name);
void YarrPatternConstructor_atomParentheticalAssertionBegin(YarrPatternConstructor *p, bool invert, MatchDirection matchDirection);
void YarrPatternConstructor_atomParentheticalModifierBegin(YarrPatternConstructor *p, uint8_t set, uint8_t unset);
void YarrPatternConstructor_atomParenthesesEnd(YarrPatternConstructor *p);
void YarrPatternConstructor_atomBackReference(YarrPatternConstructor *p, uint32_t subpatternId);
void YarrPatternConstructor_atomNamedBackReference(YarrPatternConstructor *p, uint32_t name);
void YarrPatternConstructor_atomNamedForwardReference(YarrPatternConstructor *p, uint32_t name);
void YarrPatternConstructor_quantifyAtom(YarrPatternConstructor *p, uint32_t min, uint32_t max, bool greedy);
void YarrPatternConstructor_disjunction(YarrPatternConstructor *p, bool forNextAlternative);
YarrErrorCode YarrPatternConstructor_abortErrorCode(const YarrPatternConstructor *p);
void YarrPatternConstructor_resetForReparsing(YarrPatternConstructor *p);

/// `names` takes every name of a group that was read; the numbers of the delegate are places in it. `stop` is asked now and then, NULL: never.
YarrErrorCode Yarr_parse(YarrPatternConstructor *delegate, Arena *arena, const void *pattern, uint32_t length, YarrCharSize size, YarrCompileMode mode, bool allowRegExpBufferBoundaries,
    YarrTextVector *names, JSGlobalObject *ctx);
/// RegExpBufferBoundaries: \A \z \Z. Off, as in JavaScriptCore.
extern bool Yarr_useRegExpBufferBoundaries;
/// The host's question whether it wants a stop. Weak: without the engine nobody does.
bool Yarr_isInterrupted(JSGlobalObject *ctx);
/// Doors to the engine for the names of groups: an atom of `length` code points, 0 with an exception; and giving one back. They belong to the regular expressions, a test brings its own.
JSAtom Yarr_newAtom(JSGlobalObject *ctx, const uint32_t *letters, uint32_t length);
void Yarr_freeAtom(JSGlobalObject *ctx, JSAtom atom);
/// Doors to the engine for the interpreter; without them malloc() and nobody who wants a stop. `vm` NULL: a compiler thread, whose memory counts for no limit.
void *Yarr_allocateNative(VM *vm, size_t size);
void Yarr_freeNative(VM *vm, void *data);
/// A match has taken YarrInterpretedStepsBetweenPolls steps: serves what is wanted. True: the match ends without an answer, and the exception is set.
bool Yarr_serveStop(VM *vm);
/// Yarr_byteCompile() and Yarr_interpret() for a thread with another stack. Yarr_byteCompile: NULL without an error means no memory. Yarr_interpretWith: `output` has BytecodePattern_offsetsSize()
/// words, two for each group with the match first and one more for each name that several groups have, or is NULL. On a compiler thread the match has YarrMatchLimit turns and then no answer
/// (JSRegExpResult_ErrorHitLimit); on the thread of the runtime there is no such limit, only the stop. An exception is set only for a stop: for ErrorNoMemory whoever calls throws.
BytecodePattern *Yarr_byteCompileWith(VM *vm, const void *stackLimit, YarrPattern *pattern, YarrErrorCode *error);
MatchResult Yarr_interpretWith(const MatchingContextHolder *holder, const BytecodePattern *pattern, const void *input, YarrCharSize size, uint32_t length, uint32_t start, int32_t *output, JSRegExpResult *error);
uint32_t BytecodePattern_offsetsSize(const BytecodePattern *pattern);
size_t BytecodePattern_size(const BytecodePattern *pattern);
/// The whole pattern once more in `place`, which has BytecodePattern_size() bytes and is aligned for a pointer. It calls itself for each group in a group, as deep as the compiler did.
BytecodePattern *BytecodePattern_copyTo(const BytecodePattern *pattern, void *place);
/// With `u` and `v` a match that would begin inside of a pair begins with the pair, as the standard's list of code points wants it. Neither the interpreter nor the machine code does that: who takes
/// `lastIndex` asks here first, and only for 16 bits a letter.
static inline uint32_t Yarr_startOfWholeLetter(const uint16_t *input, uint32_t length, uint32_t start, uint8_t flags)
{
    bool isInside = flags & (YarrFlag_Unicode | YarrFlag_UnicodeSets) && start && start < length && (input[start] & 0xfc00) == 0xdc00 && (input[start - 1] & 0xfc00) == 0xd800;
    return start - isInside;
}
#endif
