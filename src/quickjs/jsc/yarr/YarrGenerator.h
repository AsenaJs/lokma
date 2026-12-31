/// YarrGenerator, for the two files of Yarr's compiler: YarrJIT.c, which matches, and YarrJITSearch.c, which finds the letter where a match can begin. After yarr/YarrJIT.cpp (two-clause BSD, Apple Inc. and
/// the V8 project authors), in our own text.
#ifndef LOKMA_YARR_GENERATOR_H
#define LOKMA_YARR_GENERATOR_H
#include "YarrInternal.h"

#if defined(__x86_64__) || defined(_M_X64)
#define YARR_X64 1
#else
#define YARR_X64 0
#endif

typedef enum YarrOpCode {
    Op_BodyAlternativeBegin, Op_BodyAlternativeNext, Op_BodyAlternativeEnd, Op_NestedAlternativeBegin, Op_NestedAlternativeNext, Op_NestedAlternativeEnd, Op_SimpleNestedAlternativeBegin,
    Op_SimpleNestedAlternativeNext, Op_SimpleNestedAlternativeEnd, Op_StringListAlternativeBegin, Op_StringListAlternativeNext, Op_StringListAlternativeEnd, Op_ParenthesesSubpatternOnceBegin,
    Op_ParenthesesSubpatternOnceEnd, Op_ParenthesesSubpatternTerminalBegin, Op_ParenthesesSubpatternTerminalEnd, Op_ParenthesesSubpatternFixedCountBegin, Op_ParenthesesSubpatternFixedCountEnd,
    Op_ParenthesesSubpatternBegin, Op_ParenthesesSubpatternEnd, Op_ParentheticalAssertionBegin, Op_ParentheticalAssertionEnd, Op_Term, Op_MatchFailed
} YarrOpCode;
enum { notFound = 0xffffffff, errorCodePoint = 0xffffffff, errorCodePointAsInt = -1 };
enum {
    BackTrackInfo_begin = 0, BackTrackInfo_matchAmount = 1, BackTrackInfoBackReference_backReferenceSize = 2, BackTrackInfoParenthesesOnce_returnAddress = 1, BackTrackInfoParenthesesTerminal_entryPosition = 1,
    BackTrackInfoParentheses_returnAddress = 1, BackTrackInfoParentheses_matchAmount = 2, BackTrackInfoParentheses_parenContextHead = 3
};

typedef struct YarrOp {
    PatternAlternative *alternative;
    uint32_t index, previousOp, nextOp, beginOp, endOp;
    PatternTerm *term;
    uint8_t op, direction;
    bool isDeadCode;
    Label reentry, contentBacktrackEntryLabel;
    JumpList jumps;
    Jump zeroLengthMatch;
    uint32_t checkAdjust, checkedOffset;
    DataLabelPtr returnAddress;
    /// Only of the first repeated alternative of the body: how the beginning is looked for. The last one also stands with the others.
    struct BoyerMooreInfo *bmInfo;
    struct MaskedAlternativeInfo *maskedAltInfo;
    uint32_t bodyAltSharedLead;
    struct BodyAlternativeDispatchInfo *bodyAltDispatchInfo;
} YarrOp;

/// Where a comparison goes. `succeeded` or `failed` NULL: that answer falls through.
typedef enum PreferredTarget { NoPreference, MatchFailFallThrough, MatchSuccessFallThrough } PreferredTarget;
typedef struct MatchTargets { JumpList *succeeded, *failed; uint8_t preferred; } MatchTargets;

typedef struct ReturnAddressRecord { DataLabelPtr dataLabel; Label backtrackLocation; } ReturnAddressRecord;
typedef struct BacktrackingState {
    JumpList laterFailures;
    bool pendingFallthrough;
    Vector(DataLabelPtr) pendingReturns;
    Vector(ReturnAddressRecord) backtrackRecords;
} BacktrackingState;

typedef struct YarrGenerator {
    MacroAssembler *jit;
    Arena *arena;
    VM *vm;
    YarrCodeBlock *codeBlock;
    YarrBoyerMooreData *boyerMooreData;
    YarrJITRegisters regs;
    const void *compilerStackLimit;
    YarrPattern *pattern;
    uint8_t charSize, executionMode, failureReason, direction;
    bool decodeSurrogatePairs, unicodeIgnoreCase, decode16BitForBackreferencesWithCalls, usesSIMD, usesT2, needsInternalSubpatternOutput, containsNestedSubpatterns, useFirstNonBMPCharacterOptimization;
    uint32_t callFrameSizeInBytes, internalSubpatternOutputOffsetInFrame, parenSubpatterns, parenDuplicateNames, parenFrameSlots, numberOfCalleeSaves;
    GPRReg calleeSaves[5];
    JumpList abortExecution, stopIsWanted, hitMatchLimit, inlinedMatched, inlinedFailedMatch, stringListLengthMismatches, stringListGroupFailures;
    Vector(Call) slowReads, equivalenceCalls;
    Label slowRead, areCanonicallyEquivalent;
    Vector(YarrOp) ops;
    BacktrackingState backtrackingState;
    /// The text of the first match, for the search. NULL for an inlined match.
    const void *sample;
    uint32_t sampleLength;
    uint8_t searchKind;
} YarrGenerator;
typedef YarrGenerator G;

#define J g->jit
#define R(name) g->regs.name
#define LINK_TO(jump, label) Jump_linkTo(J, (jump), (label))
#define APPEND(list, jump) JumpList_append(J, (list), (jump))

/// What the search takes from YarrJIT.c.
void YarrGenerator_readCharacterRaw(G *g, uint32_t negativeCharacterOffset, GPRReg result), YarrGenerator_readCharacter(G *g, uint32_t negativeCharacterOffset, GPRReg result);
void YarrGenerator_matchCharacterClass(G *g, GPRReg character, GPRReg scratch, JumpList *matched, const CharacterClass *c);
const uint8_t *YarrGenerator_addLatin1Table(G *g, const uint8_t *table);
uint64_t *YarrGenerator_boyerMooreBitmap(G *g, const uint64_t map[2]);
void YarrGenerator_setMatchStartBefore(G *g, uint32_t minimumSize);
void YarrGenerator_emitStopCheck(G *g);
bool YarrGenerator_mayCall(const G *g);
uint32_t Yarr_sharedLeadSurrogate(const CharacterClass *c);

/// YarrJITSearch.c. `beginOp` is the first of the repeated alternatives.
/// Before the terms of the alternatives are put into another order.
void YarrSearch_collect(G *g, PatternDisjunction *disjunction, uint32_t firstAlternative, uint32_t beginOp);
/// Afterwards, when all operations are there.
void YarrSearch_setUpDispatch(G *g, PatternDisjunction *disjunction, uint32_t firstAlternative, uint32_t beginOp);
/// Behind the check for input: asks for a stop, then moves the index to the next letter where a match can begin. Gives true if that letter is known to be the lead that all alternatives share. It may
/// move `reentry` behind what has to run only once.
bool YarrSearch_emitPrefilters(G *g, YarrOp *op);
void YarrSearch_emitDispatch(G *g, uint32_t beginOp, bool checkedSharedLead);
void YarrSearch_linkEntries(G *g, YarrOp *op), YarrSearch_linkAdvance(G *g, YarrOp *beginOp);
/// Where to go on when the alternative of `op` has failed: another one with the same first letters, or `retryOp` is notFound and the search goes on.
uint32_t YarrSearch_retryOp(const YarrOp *op);
Label YarrSearch_advanceLabel(const YarrOp *beginOp);
#endif
