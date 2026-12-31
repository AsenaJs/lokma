/// Border 5.3 of lokma-jit: regular expressions. From the behaviour of yarr/YarrParser.h, YarrPattern, YarrInterpreter, YarrJIT, YarrJITRegisters.h, YarrMatchingContextHolder.h,
/// YarrCanonicalize.h (BSD, two or three clauses; YarrJIT and YarrPattern with other holders beside Apple) and of runtime/RegExp.h, RegExp.cpp, RegExpInlines.h, RegExpObject,
/// RegExpPrototype.cpp, RegExpMatchesArray.h (LGPL: write from the description in port-5-operations-and-proof.md), no line is copied.
///
/// It takes the place of libregexp.c. libunicode.c stays as the source of the data; the tables below are made out of it when the engine is built.
#ifndef LOKMA_YARR_H
#define LOKMA_YARR_H
#include "frame.h"
#include "assembler.h"

typedef enum YarrFlag {
    YarrFlag_HasIndices = 1 << 0, YarrFlag_Global = 1 << 1, YarrFlag_IgnoreCase = 1 << 2, YarrFlag_Multiline = 1 << 3, YarrFlag_DotAll = 1 << 4, YarrFlag_Unicode = 1 << 5,
    YarrFlag_UnicodeSets = 1 << 6, YarrFlag_Sticky = 1 << 7,
} YarrFlag;
typedef enum YarrCharSize { Char8, Char16 } YarrCharSize;
typedef enum YarrExecutionMode { MatchOnly, IncludeSubpatterns, InlineTest } YarrExecutionMode;
typedef enum YarrCompileMode { CompileMode_Legacy, CompileMode_Unicode, CompileMode_UnicodeSets } YarrCompileMode;
typedef enum YarrMatchFrom { MatchFrom_VMThread, MatchFrom_CompilerThread } YarrMatchFrom;
/// JSRegExpResult. Interpreter status. Machine code returns a start offset, JSRegExpNoMatch or JSRegExpJITCodeFailure in MatchResult.start.
typedef enum JSRegExpResult {
    JSRegExpResult_Match = 1, JSRegExpResult_NoMatch = 0, JSRegExpResult_ErrorNoMatch = -1, JSRegExpResult_JITCodeFailure = -2, JSRegExpResult_ErrorHitLimit = -3, JSRegExpResult_ErrorNoMemory = -4,
    JSRegExpResult_ErrorInternal = -5
} JSRegExpResult;
enum { quantifyInfinite = 0xffffffff, YarrMatchLimit = 100000000, maxPatternSize = 1024 * 1024, maxCapturesCount = 32768, endAnchoredFixedSizeNotSet = 0xffffffff, offsetNoMatch = 0xffffffff };
/// Words in the frame of a pattern for each kind of term. YarrPattern's setupOffsets reserves them, interpreter and compiler use them: all three take the numbers from here.
enum {
    YarrStackSpaceForBackTrackInfoPatternCharacter = 2, YarrStackSpaceForBackTrackInfoCharacterClass = 2, YarrStackSpaceForBackTrackInfoBackReference = 3, YarrStackSpaceForBackTrackInfoAlternative = 1,
    YarrStackSpaceForBackTrackInfoParentheticalAssertion = 1, YarrStackSpaceForBackTrackInfoParenthesesOnce = 2, YarrStackSpaceForBackTrackInfoParenthesesTerminal = 2,
    YarrStackSpaceForBackTrackInfoParentheses = 4, YarrStackSpaceForDotStarEnclosure = 1
};

/// Which letters are the same with `i`. Two tables, because the standard has two rules: without u and v by toUpperCase, one 16-bit letter to one (UCS2); with them by simple case folding over all
/// of Unicode. U+212A (Kelvin) is `k` in the second and not in the first. Each table is a list of ranges that covers everything without a gap, found by halving.
///
/// Part Y1 makes both when the engine is built, by asking lre_canonicalize(c, false) and (c, true) for each c and sorting the letters with equal answers into sets, as YarrCanonicalizeUCS2.js does
/// with toUpperCase. A set with one member is Unique, with two a pair at a distance, with more a CanonicalizeSet. Parser, interpreter and compiler ask these tables and never lre_canonicalize.
typedef enum UCS2CanonicalizationType {
    CanonicalizeUnique, CanonicalizeSet, CanonicalizeRangeLo, CanonicalizeRangeHi, CanonicalizeAlternatingAligned, CanonicalizeAlternatingUnaligned
} UCS2CanonicalizationType;
typedef struct CanonicalizationRange { uint32_t begin, end, value; UCS2CanonicalizationType type; } CanonicalizationRange;
extern const size_t ucs2CanonicalizationRanges, unicodeCanonicalizationRanges;
extern const CanonicalizationRange ucs2RangeInfo[], unicodeRangeInfo[];
/// By `value` of a CanonicalizeSet: its letters, 0 behind the last.
extern const uint32_t *const ucs2CharacterSetInfo[], *const unicodeCharacterSetInfo[];
extern const uint16_t latin1CanonicalizationTable[256];
bool Yarr_areUCS2CanonicallyEquivalent(uint16_t a, uint16_t b), Yarr_areUnicodeCanonicallyEquivalent(uint32_t a, uint32_t b);
/// ucs2CanonicalRangeInfoFor(), unicodeCanonicalRangeInfoFor(): the range that `ch` lies in, never NULL.
const CanonicalizationRange *Yarr_ucs2CanonicalRangeInfoFor(uint32_t ch), *Yarr_unicodeCanonicalRangeInfoFor(uint32_t ch);
/// getCanonicalPair(): the other letter; not for a range that is Unique or a Set.
uint32_t Yarr_getCanonicalPair(const CanonicalizationRange *info, uint32_t ch);


/// CharacterClass: the four lists are sorted and lie apart. `table` has 65,536 bytes and belongs to a class that the engine brings with it; `tableInverted` is about it alone. `latin1Table` has 256
/// bytes and is made when there are two entries or more that span 64 letters or more. `strings` only with the flag v. `characterWidths` 0: not known yet, which is not "neither".
enum { CharacterClassWidths_Unknown = 0, CharacterClassWidths_HasBMPChars = 1, CharacterClassWidths_HasNonBMPChars = 2, CharacterClassWidths_HasBothBMPAndNonBMP = 3 };
typedef struct CharacterRange { uint32_t begin, end; } CharacterRange;
struct YarrText { uint32_t *letters; uint32_t length; };
typedef Vector(uint32_t) CharacterVector;
typedef Vector(CharacterRange) CharacterRangeVector;
typedef Vector(struct YarrText) YarrTextVector;
typedef struct CharacterClass {
    CharacterVector matches8, matches32;
    CharacterRangeVector ranges8, ranges32;
    YarrTextVector strings;
    uint8_t *latin1Table;
    const char *table;
    uint8_t characterWidths;
    bool tableInverted, anyCharacter, inCanonicalForm;
} CharacterClass;
static inline bool CharacterClass_hasNonBMPCharacters(const CharacterClass *c) { return c->characterWidths & CharacterClassWidths_HasNonBMPChars; }
static inline bool CharacterClass_hasOneCharacterSize(const CharacterClass *c) { return c->characterWidths == CharacterClassWidths_HasBMPChars || c->characterWidths == CharacterClassWidths_HasNonBMPChars; }
static inline bool CharacterClass_hasSingleCharacters(const CharacterClass *c) { return c->matches8.size || c->ranges8.size || c->matches32.size || c->ranges32.size; }
/// YarrPattern::anyCharacterClass() and its nine neighbours: one of each in a process, so that two may be compared by address.
typedef enum SharedCharacterClass {
    SharedCharacterClass_any, SharedCharacterClass_newline, SharedCharacterClass_digits, SharedCharacterClass_spaces, SharedCharacterClass_wordchar, SharedCharacterClass_wordUnicodeIgnoreCaseChar,
    SharedCharacterClass_nondigits, SharedCharacterClass_nonspaces, SharedCharacterClass_nonwordchar, SharedCharacterClass_nonwordUnicodeIgnoreCaseChar, SharedCharacterClass_Count
} SharedCharacterClass;
const CharacterClass *Yarr_sharedCharacterClass(SharedCharacterClass which);
/// CharacterClassBitTable: bits for the letters below `limit`, at most 0x20000. words[wordIndices[c >> 6]] has the bit c & 63; equal words are kept once.
typedef struct CharacterClassBitTable { uint32_t limit, numberOfWords; const uint16_t *wordIndices; const uint64_t *words; } CharacterClassBitTable;
/// `name` and `value` of \p{name=value}, or `value` NULL. NULL without an error for a name that does not exist: a syntax error of the parser. The names are those of the standard's tables, exactly
/// as written there; a property of texts (\p{RGI_Emoji}) only with CompileMode_UnicodeSets.
const CharacterClass *Yarr_unicodeCharacterClass(Arena *arena, const char *name, const char *value, YarrCompileMode mode);

typedef enum PatternTermType {
    Term_AssertionBOL, Term_AssertionEOL, Term_AssertionBOI, Term_AssertionEOI, Term_AssertionWordBoundary, Term_PatternCharacter, Term_CharacterClass, Term_NumberedBackReference,
    Term_NamedBackReference, Term_NumberedForwardReference, Term_NamedForwardReference, Term_ParenthesesSubpattern, Term_ParentheticalAssertion, Term_DotStarEnclosure
} PatternTermType;
typedef enum QuantifierType { Quantifier_FixedCount, Quantifier_Greedy, Quantifier_NonGreedy } QuantifierType;
typedef enum MatchDirection { Match_Forward, Match_Backward } MatchDirection;
typedef struct PatternDisjunction PatternDisjunction;
typedef struct PatternTerm {
    uint8_t type, quantityType, matchDirection;
    /// The flags where this term stands: (?i:...) changes them inside.
    uint8_t currentFlags;
    bool capture, invert, withOptionalLineTerminator;
    /// Set when what follows can never begin with a letter that this term takes: the term gives nothing back.
    bool possessive;
    uint32_t quantityMinCount, quantityMaxCount;
    union {
        uint32_t patternCharacter;
        const CharacterClass *characterClass;
        uint32_t backReferenceSubpatternId;
        struct { PatternDisjunction *disjunction; uint32_t subpatternId, lastSubpatternId; bool isCopy, isTerminal, isStringList, isEOLStringList; } parentheses;
        struct { bool bolAnchor, eolAnchor; } anchors;
    };
    /// Letters before this term in its alternative, and its first word in the frame of the pattern.
    uint32_t inputPosition, frameLocation;
} PatternTerm;
typedef struct PatternAlternative {
    Vector(PatternTerm) terms;
    PatternDisjunction *parent;
    uint32_t minimumSize, firstSubpatternId, lastSubpatternId;
    uint8_t direction;
    bool onceThrough, hasFixedSize, startsWithBOL, containsBOL, isLastAlternative;
} PatternAlternative;
struct PatternDisjunction { Vector(PatternAlternative *) alternatives; PatternAlternative *parent; uint32_t minimumSize, callFrameSize; bool hasFixedSize; };

/// Patterns that need no matcher at all.
typedef enum SpecificPattern {
    Specific_None, Specific_Atom, Specific_LeadingSpacesStar, Specific_LeadingSpacesPlus, Specific_TrailingSpacesStar, Specific_TrailingSpacesPlus,
    Specific_LeadingOrTrailingSpacesStar, Specific_LeadingOrTrailingSpacesPlus, Specific_Newlines, Specific_OptionalCRThenLF
} SpecificPattern;
typedef struct YarrPattern {
    /// Everything below lies in it, and it ends with the compile.
    Arena *arena;
    PatternDisjunction *body;
    uint8_t flags, executionMode, specificPattern;
    bool containsBackreferences, containsBOL, containsLookbehinds, containsUnsignedLengthPattern, containsModifiers, hasCopiedParenSubexpressions, hasNamedCaptureGroups, saveInitialStartValue;
    uint32_t endAnchoredFixedSize, numSubpatterns, initialStartValueFrameLocation, numDuplicateNamedCaptureGroups, maxParenContextFrameSize;
    /// By number of the group: its name or 0, and the number of the name if several groups have it.
    JSAtom *captureGroupNames;
    uint32_t *duplicateNamedGroupForSubpatternId;
    /// For each name: how many words follow, then the number of the group, or for a name that several groups have the number of the name and then those of its groups.
    struct YarrNamedGroup { JSAtom name; uint32_t count; const uint32_t *parenIndices; } *namedGroupToParenIndices;
    uint32_t numberOfNames;
    struct YarrText atom;
} YarrPattern;
/// ErrorCode in its order. A hard error fails for every text, and the RegExp keeps it (RegExp_ParseError). The last two are not hard: the RegExp goes back to RegExp_NotCompiled and the next match tries
/// again. TooManyDisjunctions: no stack while compiling, a RangeError. Interrupted is ours: the host wanted a stop while a long pattern was read; its exception is set.
typedef enum YarrErrorCode {
    YarrError_NoError, YarrError_PatternTooLarge, YarrError_QuantifierOutOfOrder, YarrError_QuantifierWithoutAtom, YarrError_QuantifierTooLarge, YarrError_QuantifierIncomplete, YarrError_CantQuantifyAtom,
    YarrError_MissingParentheses, YarrError_BracketUnmatched, YarrError_ParenthesesUnmatched, YarrError_ParenthesesTypeInvalid, YarrError_InvalidGroupName, YarrError_DuplicateGroupName,
    YarrError_CharacterClassUnmatched, YarrError_CharacterClassRangeOutOfOrder, YarrError_CharacterClassRangeInvalid, YarrError_ClassStringDisjunctionUnmatched, YarrError_EscapeUnterminated,
    YarrError_InvalidUnicodeEscape, YarrError_InvalidUnicodeCodePointEscape, YarrError_InvalidBackreference, YarrError_InvalidNamedBackReference, YarrError_InvalidIdentityEscape,
    YarrError_InvalidOctalEscape, YarrError_InvalidControlLetterEscape, YarrError_InvalidUnicodePropertyExpression, YarrError_OffsetTooLarge, YarrError_InvalidRegularExpressionFlags,
    YarrError_InvalidClassSetOperation, YarrError_NegatedClassSetMayContainStrings, YarrError_InvalidClassSetCharacter, YarrError_InvalidRegularExpressionModifier, YarrError_TooManyCaptures,
    YarrError_FrameTooLarge, YarrError_TooManyDisjunctions, YarrError_Interrupted
} YarrErrorCode;
static inline bool Yarr_hasHardError(YarrErrorCode e) { return e != YarrError_NoError && e < YarrError_TooManyDisjunctions; }
/// The text that stock Bun shows behind "Invalid regular expression: ".
const char *Yarr_errorMessage(YarrErrorCode e);
/// Parses and does the seven passes of YarrPattern::compile in their order. `stackLimit`: as in MatchingContextHolder, never NULL; the passes that call themselves end there with an error.
/// `ctx` NULL: on a compiler thread. Then nobody asks whether the host wants a stop, and the groups have no names (captureGroupNames and `name` are 0); that they have some is still told.
/// Otherwise the pattern holds one reference to the atom of each name until YarrPattern_end().
YarrErrorCode YarrPattern_new(JSGlobalObject *ctx, YarrPattern *out, Arena *arena, const void *pattern, uint32_t length, YarrCharSize size, uint8_t flags, YarrExecutionMode mode,
    const void *stackLimit);
/// Gives the atoms back, not the arena. Whoever took them over sets numberOfNames to 0 before.
void YarrPattern_end(JSGlobalObject *ctx, YarrPattern *pattern);
/// The parser alone, without a tree: at the birth of a literal.
YarrErrorCode Yarr_checkSyntax(JSGlobalObject *ctx, const void *pattern, uint32_t length, YarrCharSize size, uint8_t flags);

/// The other half of a match, in the frame of whoever calls. `stackLimit` is VM.softStackLimit on the thread of the runtime, that of its own stack on a compiler thread. `freeList` holds the contexts of
/// parentheses that are free again (x64; arm64 keeps it in a register). While the thread of the runtime matches, VM.executingRegExp names the expression, for the sampler and the collector.
typedef struct MatchingContextHolder { VM *vm; void *stackLimit, *freeList; uint8_t matchFrom; } MatchingContextHolder;
_Static_assert(offsetof(MatchingContextHolder, stackLimit) == 8 && offsetof(MatchingContextHolder, freeList) == 16, "machine code reads both");
/// start: the first letter of the match, or one of the two below; end: behind the last one.
typedef struct MatchResult { uint64_t start, end; } MatchResult;
_Static_assert(sizeof(MatchResult) == 16 && offsetof(MatchResult, end) == 8, "two registers");
#define JSRegExpNoMatch UINT64_MAX
/// Machine code gave up, before it has written anything that counts. The only way in which it can: too little stack, the match limit, a form that it does not know, and a stop that somebody wants (ours).
/// Whoever called goes to RegExp_match, and that decides. DFG and FTL compare the low 32 bits with -2 and then call operationRegExpTest: an inlined match can never turn a stop into "no match".
#define JSRegExpJITCodeFailure ((uint64_t)JSRegExpResult_JITCodeFailure)
_Static_assert(JSRegExpJITCodeFailure == UINT64_MAX - 1, "-2");

/// A stop that somebody wants (departure D1). Machine code compares VM.trapBits, by its absolute address, with this mask where the match begins at the next letter, where a repeated group takes a context,
/// and where a variable term is entered again on the way back; if a bit is set it gives JSRegExpJITCodeFailure. A search that only goes forwards asks after every 2^20 letters. Other traps wait for the end of the match, as all do in JavaScriptCore.
///
/// RegExp_match, on the thread of the runtime, after a JITCodeFailure:
///   1. if a bit of the mask is set, VMTraps_handleTraps(). An exception: the match has failed with it, `lastIndex` and RegExp.$1 stay as they were;
///   2. otherwise the interpreter does this match from its beginning. It never gives up for a trap: it asks after every YarrInterpretedStepsBetweenPolls steps, serves the trap where it stands and goes on.
/// So a match begins at most twice, and traps that come faster than a match takes cannot keep it from ending. On a compiler thread nothing is served: no answer.
enum { YarrTrapMask = NeedTermination | NeedWatchdogCheck, YarrInterpretedStepsBetweenPolls = 10000 };

/// The form of all four entries. `output` has two words for each group, the first pair is the match; NULL for match-only code. The SysV convention everywhere, on Windows too.
typedef JIT_OPERATION_ATTRIBUTES MatchResult YarrJITCode(const void *input, uint64_t start, uint64_t length, int32_t *output, MatchingContextHolder *context);
typedef struct YarrInlineStats { uint32_t codeSize, stackSize; bool needsTemp2; _Atomic bool canInline; } YarrInlineStats;
/// YarrBoyerMooreData: bitmaps of 128 bits and tables of 256 bytes, equal bitmaps once. The code has their addresses, so they live as long as it does: those of the four codes in YarrCodeBlock, those of
/// an inlined match in the CommonData of the DFG or FTL code that contains it, NOT in the RegExp.
typedef struct YarrBoyerMooreData { Vector(uint64_t *) maps; Vector(uint8_t *) latin1Tables; } YarrBoyerMooreData;
typedef enum YarrSearchKind {
    YarrSearch_Letters = 1 << 0, YarrSearch_Bitmap = 1 << 1, YarrSearch_VectorTable = 1 << 2, YarrSearch_VectorWords = 1 << 3, YarrSearch_SharedLead = 1 << 4, YarrSearch_DispatchTable = 1 << 5,
    YarrSearch_DispatchClasses = 1 << 6, YarrSearch_LongStride = 1 << 7
} YarrSearchKind;
typedef enum YarrJITFailureReason { YarrJIT_NoFailure, YarrJIT_Lookbehind, YarrJIT_ParenthesisNestedTooDeep, YarrJIT_ExecutableMemoryAllocationFailure, YarrJIT_OffsetTooLarge } YarrJITFailureReason;
/// YarrCodeBlock: up to four codes for one expression: 8 or 16 bits a letter, with or without groups. Each is made when it is first wanted.
typedef struct YarrCodeBlock {
    ExecutableMemoryHandle *code[2], *matchOnly[2];
    YarrInlineStats matchOnlyStats[2];
    /// YarrSearchKind bits of the code made last: how it looks for the beginning. For the proof and for whoever prints codes.
    uint8_t searchKind;
    YarrBoyerMooreData boyerMooreData;
    /// Only the four codes use these, never an inlined match.
    Vector(CharacterClassBitTable *) characterClassBitTables;
    struct RegExp *regExp;
    uint8_t failureReason;
} YarrCodeBlock;
/// Gives back the four codes and the tables that they read. The block belongs to whoever made it and is empty afterwards. For the tables of an inlined match: a block with only `boyerMooreData` set.
void YarrCodeBlock_clear(VM *vm, YarrCodeBlock *codeBlock);
/// The tables of inlined matches. They lie on the heap of C and belong to no VM, because a compiler thread makes them. NULL is allowed.
void YarrBoyerMooreData_free(YarrBoyerMooreData *data);
/// `sample`: the text of the first match. 128 letters of its middle say which letters are rare, and the search in front of the match looks for those.
void Yarr_jitCompile(VM *vm, YarrPattern *pattern, YarrCharSize size, const void *sample, uint32_t sampleLength, YarrCodeBlock *out, YarrExecutionMode mode);

typedef struct YarrJITRegisters {
    GPRReg input, index, length, output, matchingContext, freelistRegister, returnRegister, returnRegister2, regT0, regT1, regT2, regT3, remainingMatchCount, unicodeInputAndTrail, unicodeAndSubpatternIdTemp,
        endOfStringAddress, firstCharacterAdditionalReadSize;
    /// Of the search. An inlined match has none: 0 and InvalidReg are both no register for vectors.
    FPRReg vectorTemp0, vectorTemp1, vectorTemp2, vectorTemp3, vectorTemp4, vectorInput0, vectorInput1, vectorInput2, vectorInput3, vectorScratch0, vectorScratch1, vectorScratch2, vectorScratch3;
} YarrJITRegisters;
/// YarrJITDefaultRegisters: those of the four codes. The first five are where the C convention brings the arguments, but on x64 the fifth comes in r8 and is moved to rbx if the pattern needs it. Of
/// the callee's registers the code saves those that it uses.
#if defined(__x86_64__) || defined(_M_X64)
#define YARR_JIT_DEFAULT_REGISTERS ((YarrJITRegisters){ .input = X86_edi, .index = X86_esi, .length = X86_edx, .output = X86_ecx, .matchingContext = X86_ebx, .freelistRegister = InvalidReg, \
    .returnRegister = X86_eax, .returnRegister2 = X86_edx, .regT0 = X86_eax, .regT1 = X86_r9, .regT2 = X86_r10, .regT3 = X86_r8, .remainingMatchCount = X86_r12, .unicodeInputAndTrail = X86_r13, \
    .unicodeAndSubpatternIdTemp = X86_r14, .endOfStringAddress = X86_r15, .firstCharacterAdditionalReadSize = InvalidReg, \
    .vectorTemp0 = firstFPRIndex + 0, .vectorTemp1 = firstFPRIndex + 1, .vectorTemp2 = firstFPRIndex + 2, .vectorTemp3 = firstFPRIndex + 3, .vectorTemp4 = firstFPRIndex + 4, .vectorInput0 = firstFPRIndex + 5, .vectorInput1 = firstFPRIndex + 6, .vectorInput2 = firstFPRIndex + 7, .vectorInput3 = firstFPRIndex + 8, .vectorScratch0 = firstFPRIndex + 9, .vectorScratch1 = firstFPRIndex + 10, .vectorScratch2 = firstFPRIndex + 11, .vectorScratch3 = firstFPRIndex + 12 })
#else
#define YARR_JIT_DEFAULT_REGISTERS ((YarrJITRegisters){ .input = 0, .index = 1, .length = 2, .output = 3, .matchingContext = 4, .freelistRegister = 13, .returnRegister = 0, .returnRegister2 = 1, \
    .regT0 = 6, .regT1 = 7, .regT2 = 8, .regT3 = 14, .remainingMatchCount = 9, .unicodeInputAndTrail = 10, .unicodeAndSubpatternIdTemp = 5, .endOfStringAddress = 15, .firstCharacterAdditionalReadSize = 12, \
    .vectorTemp0 = firstFPRIndex + 0, .vectorTemp1 = firstFPRIndex + 1, .vectorTemp2 = firstFPRIndex + 2, .vectorTemp3 = firstFPRIndex + 3, .vectorTemp4 = firstFPRIndex + 4, .vectorInput0 = firstFPRIndex + 16, .vectorInput1 = firstFPRIndex + 17, .vectorInput2 = firstFPRIndex + 18, .vectorInput3 = firstFPRIndex + 19, .vectorScratch0 = firstFPRIndex + 20, .vectorScratch1 = firstFPRIndex + 21, .vectorScratch2 = firstFPRIndex + 22, .vectorScratch3 = firstFPRIndex + 23 })
#endif
/// For DFG and FTL (RegExpTestInline): parses the pattern anew with InlineTest and writes match-only code into the middle of theirs, with registers that they choose. At the end returnRegister has the
/// start, JSRegExpNoMatch or JSRegExpJITCodeFailure, and the last one goes to the slow operation. Never vectors, calls or groups (YarrInlineStats.canInline). `stackLimit`: of the compiler thread.
void Yarr_jitCompileInlinedTest(MacroAssembler *jit, VM *vm, const void *stackLimit, JSString *pattern, uint8_t flags, YarrCharSize size, YarrBoyerMooreData *data, const YarrJITRegisters *registers, uint32_t reservedFrameSize);

/// YarrInterpreter: ByteDisjunction, made from the same tree. For a build without machine code it is the only one. `error` is JSRegExpResult_NoMatch if the answer counts; otherwise the match has NOT been
/// decided, `output` means nothing and an exception is set: ErrorNoMemory, or a stop (ErrorInternal). JavaScriptCore answers "no match" there and at its limit (departure D2).
typedef struct BytecodePattern BytecodePattern;
BytecodePattern *Yarr_byteCompile(VM *vm, YarrPattern *pattern, YarrErrorCode *error);
MatchResult Yarr_interpret(VM *vm, const BytecodePattern *pattern, const void *input, YarrCharSize size, uint32_t length, uint32_t start, int32_t *output, JSRegExpResult *error);
void BytecodePattern_free(VM *vm, BytecodePattern *pattern);

/// RegExp: one cell for each pair (pattern, flags) of a runtime, found in RegExpCache. Objects point at it. It takes the place of the text with bytecode in JSRegExp.
typedef enum RegExpState { RegExp_ParseError, RegExp_JITCode, RegExp_ByteCode, RegExp_NotCompiled } RegExpState;
typedef struct RegExp {
    JSCell cell;
    JSString *pattern;
    uint8_t flags, state, specificPattern, constructionErrorCode;
    bool isComingFromLiteral, sourceIsKnownToBePattern, hasMetadata;
    uint32_t numSubpatterns, minimumSize, offsetVectorSize;
    JSString *atom;
    BytecodePattern *bytecode;
    YarrCodeBlock *jitCode;
    /// The address of the match-only code for 8 bits, or NULL: DFG calls it without a look at anything else.
    const void *directMatchOnly8BitJITCode;
    uint64_t *firstCharacterBitmap;
    int32_t *ovector;
    struct RegExpRareData { JSAtom *captureGroupNames; uint32_t *duplicateNamedGroupForSubpatternId; uint32_t numDuplicateNamedCaptureGroups, numberOfNames; struct YarrNamedGroup *namedGroupToParenIndices; Structure *cachedGroupsStructure; } *rareData;
    Lock lock;
} RegExp;
/// RegExpObject: one word holds the address of the RegExp and two flags in its lowest bits; `lastIndex` is a field, not a property. Compiled code tests a flag in the word and masks it out.
typedef struct RegExpObject { JSObject object; uintptr_t regExpAndFlags; EncodedJSValue lastIndex; } RegExpObject;
enum { RegExpObject_lastIndexIsNotWritableFlag = 1, RegExpObject_legacyFeaturesDisabledFlag = 2, RegExpObject_flagsMask = 3 };
static inline RegExp *RegExpObject_regExp(const RegExpObject *o) { return (RegExp *)(o->regExpAndFlags & ~(uintptr_t)RegExpObject_flagsMask); }
static inline bool RegExpObject_lastIndexIsWritable(const RegExpObject *o) { return !(o->regExpAndFlags & RegExpObject_lastIndexIsNotWritableFlag); }
static inline bool RegExpObject_areLegacyFeaturesEnabled(const RegExpObject *o) { return !(o->regExpAndFlags & RegExpObject_legacyFeaturesDisabledFlag); }
/// NULL with a SyntaxError.
RegExp *RegExp_create(JSGlobalObject *ctx, JSString *pattern, uint8_t flags, bool isLiteral);
/// The only two ways to match. They choose: too short, a plain text to look for, machine code, the interpreter. Whoever calls asks for an exception before it believes JSRegExpNoMatch: a pattern that
/// could not be compiled, no memory and a stop have thrown. Only a match or a real "no match" writes `lastIndex`.
MatchResult RegExp_match(JSGlobalObject *ctx, RegExp *regExp, JSString *flat, uint32_t start);
MatchResult RegExp_matchWithGroups(JSGlobalObject *ctx, RegExp *regExp, JSString *flat, uint32_t start, int32_t *ovector);
/// On a compiler thread: only code and bytecode that exist. False: it has to be asked at run time.
bool RegExp_matchConcurrently(VM *vm, RegExp *regExp, const JSString *flat, uint32_t start, MatchResult *result);

/// RegExpCachedResult: `RegExp.$1` and its like. A match writes `result`, `lastInput`, `lastRegExp` and sets the two flags to false; the rest is worked out when somebody asks, which sets `reified`.
/// Machine code writes only the low 32 bits of `start` and `end`, so nobody may ever leave anything in the upper ones: a failed match writes nothing here. All six pointers are visited.
typedef struct RegExpCachedResult {
    MatchResult result;
    bool reified, oneCharacterMatch;
    JSString *lastInput;
    RegExp *lastRegExp;
    JSObject *reifiedResult;
    JSString *reifiedInput, *reifiedLeftContext, *reifiedRightContext;
} RegExpCachedResult;
_Static_assert(offsetof(RegExpCachedResult, reified) == 16 && offsetof(RegExpCachedResult, oneCharacterMatch) == 17, "as in JavaScriptCore");
_Static_assert(offsetof(RegExpCachedResult, lastInput) == 24 && offsetof(RegExpCachedResult, lastRegExp) == 32, "as in JavaScriptCore");
_Static_assert(offsetof(RegExpObject, lastIndex) == offsetof(RegExpObject, regExpAndFlags) + 8, "as in JavaScriptCore");
RegExpCachedResult *JSGlobalObject_regExpCachedResult(JSGlobalObject *ctx);
/// What the JSContext of quickjs-ng gets and FTL reads by address, as VMFields (frame.h) is for the runtime. `regExpGlobalData` begins with the cached result, as in JavaScriptCore.
/// `canDoASCIIUCADUCETLocaleCompare`: `localeCompare` may compare two texts of ASCII letters by the fast table. Set once, when the collator is made, and never cleared, so compiled code may keep a true.
typedef struct JSGlobalObjectFields {
    struct { RegExpCachedResult cachedResult; } regExpGlobalData;
    bool canDoASCIIUCADUCETLocaleCompare;
} JSGlobalObjectFields;
JSGlobalObjectFields *JSGlobalObject_fields(JSGlobalObject *ctx);
#endif
