/// Yarr's matcher: the class Interpreter<CharType> with InputStream. After yarr/YarrInterpreter.cpp (BSD, two clauses; Copyright (C) 2009-2025 Apple Inc., Copyright (C) 2010 Peter Varga, University
/// of Szeged). YarrInterpreterLatin1.c and YarrInterpreterUTF16.c compile it once each.
///
/// Every kind of term has one handler for matching and one for stepping back. A handler moves the term and jumps to the handler of the next one, so no large function pays for the registers of all.
/// Where the compiler cannot promise such a jump, the handler comes back and a loop calls the next one.
///
/// Ours, not JavaScriptCore's: the question whether somebody wants a stop. Stepping back, a turn of parentheses and every 64 letters of a run each cost one step, and after
/// YarrInterpretedStepsBetweenPolls steps YarrInterpreter_poll() asks; a run of letters asks by itself after every 2^20.
#include "YarrInterpreter.h"

#define ALWAYS_INLINE static inline __attribute__((always_inline))
#define UNLIKELY(x) __builtin_expect(!!(x), 0)
#define RELEASE_ASSERT(x) do { if (UNLIKELY(!(x))) __builtin_trap(); } while (0)
#if defined(__has_attribute)
#if __has_attribute(musttail)
#define MUST_TAIL_CALL __attribute__((musttail))
#endif
#if defined(MUST_TAIL_CALL) && __has_attribute(preserve_none) && (defined(__x86_64__) || defined(__aarch64__))
#define PRESERVE_NONE __attribute__((preserve_none))
#endif
#endif
#ifndef PRESERVE_NONE
#define PRESERVE_NONE
#endif

typedef YarrInterpreter Interpreter;
enum { errorCodePoint = 0xffffffff, lettersBetweenPolls = 1 << 20, lettersInOneStep = 64 };

ALWAYS_INLINE bool isBMP(uint32_t ch) { return ch < 0x10000; }
ALWAYS_INLINE bool isLead(uint32_t ch) { return (ch & 0xfffffc00) == 0xd800; }
ALWAYS_INLINE bool isTrail(uint32_t ch) { return (ch & 0xfffffc00) == 0xdc00; }
ALWAYS_INLINE uint32_t supplementary(uint32_t lead, uint32_t trail) { return (lead << 10) + trail - ((0xd800 << 10) + 0xdc00 - 0x10000); }
ALWAYS_INLINE bool isASCII(uint32_t ch) { return ch < 0x80; }
ALWAYS_INLINE uint32_t toASCIIUpper(uint32_t ch) { return ch - 'a' < 26 ? ch - 32 : ch; }
ALWAYS_INLINE bool isASCIIUpperEqual(uint32_t a, uint32_t b) { return toASCIIUpper(a) == toASCIIUpper(b); }
ALWAYS_INLINE uint32_t lettersOf(uint32_t ch) { return isBMP(ch) ? 1 : 2; }
ALWAYS_INLINE uint32_t offsetAt(MatchDirection direction, uint32_t position, uint32_t negativePositionOffset) { return direction == Match_Forward ? position - negativePositionOffset : position + negativePositionOffset; }

ALWAYS_INLINE uint32_t positionAt(const Interpreter *self, MatchDirection direction, uint32_t negativePositionOffset)
{
    if (direction == Match_Forward) RELEASE_ASSERT(self->pos >= negativePositionOffset);
    else RELEASE_ASSERT(negativePositionOffset <= self->length - self->pos);
    return offsetAt(direction, self->pos, negativePositionOffset);
}

ALWAYS_INLINE uint32_t characterIndex(const Interpreter *self, MatchDirection direction, uint32_t negativePositionOffset)
{
    uint32_t position = positionAt(self, direction, negativePositionOffset);
    return direction == Match_Forward ? position : position - 1;
}

ALWAYS_INLINE uint32_t readCodePoint(const Interpreter *self, MatchDirection direction, uint32_t index)
{
    const CharType *input = self->input;
    RELEASE_ASSERT(index < self->length);
    uint32_t result = input[index];
    if (sizeof(CharType) == 1 || !self->decodeSurrogatePairs || (result & 0xf800) != 0xd800) return result;
    bool leadsPair = isLead(result) && index + 1 < self->length && isTrail(input[index + 1]);
    bool trailsPair = isTrail(result) && index > 0 && isLead(input[index - 1]);
    if (direction == Match_Forward) return leadsPair ? supplementary(result, input[index + 1]) : trailsPair ? errorCodePoint : result;
    return trailsPair ? supplementary(input[index - 1], result) : leadsPair ? errorCodePoint : result;
}

ALWAYS_INLINE bool checkInput(Interpreter *self, MatchDirection direction, uint32_t count)
{
    if (direction == Match_Forward) {
        if (count > self->length - self->pos) return false;
        self->pos += count;
        return true;
    }
    if (self->pos < count) return false;
    self->pos -= count;
    return true;
}

ALWAYS_INLINE void uncheckInput(Interpreter *self, MatchDirection direction, uint32_t count)
{
    if (direction == Match_Forward) {
        RELEASE_ASSERT(self->pos >= count);
        self->pos -= count;
        return;
    }
    RELEASE_ASSERT(count <= self->length - self->pos);
    self->pos += count;
}

ALWAYS_INLINE uint32_t readCheckedDontAdvance(const Interpreter *self, MatchDirection direction, uint32_t negativePositionOffset)
{
    return readCodePoint(self, direction, characterIndex(self, direction, negativePositionOffset));
}

ALWAYS_INLINE uint32_t readChecked(Interpreter *self, MatchDirection direction, uint32_t negativePositionOffset)
{
    uint32_t result = readCheckedDontAdvance(self, direction, negativePositionOffset);
    if (result == errorCodePoint || isBMP(result)) return result;
    return checkInput(self, direction, 1) ? result : errorCodePoint;
}

ALWAYS_INLINE uint32_t readSurrogatePairChecked(const Interpreter *self, MatchDirection direction, uint32_t negativePositionOffset)
{
    uint32_t result = readCheckedDontAdvance(self, direction, negativePositionOffset);
    return isBMP(result) ? errorCodePoint : result;
}

ALWAYS_INLINE void uncheckCodePoint(Interpreter *self, MatchDirection direction, uint32_t negativePositionOffset)
{
    uncheckInput(self, direction, 1);
    if (sizeof(CharType) == 1 || !self->decodeSurrogatePairs) return;
    if (!isBMP(readCodePoint(self, direction == Match_Forward ? Match_Backward : Match_Forward, characterIndex(self, direction, negativePositionOffset)))) uncheckInput(self, direction, 1);
}

/// In a run of letters: asks after every 2^20 of them. False: a stop.
ALWAYS_INLINE bool mayGoOn(Interpreter *self, uint32_t letters) { return !UNLIKELY(letters % lettersBetweenPolls == lettersBetweenPolls - 1) || YarrInterpreter_poll(self); }
ALWAYS_INLINE bool countLetters(Interpreter *self, uint32_t letters)
{
    self->stepsUntilPoll -= (int32_t)(letters % lettersBetweenPolls / lettersInOneStep);
    return !UNLIKELY(self->stepsUntilPoll <= 0) || YarrInterpreter_poll(self);
}
ALWAYS_INLINE uint32_t poolMark(const Interpreter *self)
{
    const BumpPointerPool *pool = self->allocatorPool;
    return pool->baseMark + (uint32_t)(pool->current - pool->start);
}
ALWAYS_INLINE void rewindPool(Interpreter *self, uint32_t mark)
{
    if (UNLIKELY(poolMark(self) != mark)) YarrInterpreter_rewind(self, mark);
}

ALWAYS_INLINE bool testCharacterClass(const CharacterClass *characterClass, uint32_t ch)
{
    if (characterClass->anyCharacter) return true;
    if (characterClass->table && isBMP(ch)) return characterClass->table[ch];
    if (characterClass->latin1Table && (sizeof(CharType) == 1 || ch < 0x100)) return characterClass->latin1Table[ch];
    return Yarr_testCharacterClass(characterClass, ch);
}

/// The three ways in which a term looks at letters.
typedef enum Check { Check_Character, Check_CasedCharacter, Check_CharacterClass } Check;
ALWAYS_INLINE bool check(Interpreter *self, Check kind, MatchDirection direction, const ByteTerm *term, uint32_t negativeInputOffset)
{
    uint32_t ch = readChecked(self, direction, negativeInputOffset);
    if (kind == Check_Character) return term->atom.patternCharacter == ch;
    if (kind == Check_CasedCharacter) return term->atom.casedCharacter.lo == ch || term->atom.casedCharacter.hi == ch;
    if (ch == errorCodePoint) return false;
    return testCharacterClass(term->atom.characterClass, ch) != term->invert;
}

ALWAYS_INLINE bool matchFixedCount(Interpreter *self, Check kind, MatchDirection direction, const ByteTerm *term)
{
    uint32_t position = self->pos, count = term->atom.quantityMaxCount, matchAmount = 0;
    bool isPair = false;
    if (sizeof(CharType) == 1) isPair = kind == Check_Character && !isBMP(term->atom.patternCharacter);
    else if (self->isEitherUnicodeCompilation) {
        if (kind == Check_Character) isPair = !isBMP(term->atom.patternCharacter);
        else if (kind == Check_CharacterClass) isPair = !term->invert && term->atom.characterClass->characterWidths == CharacterClassWidths_HasNonBMPChars;
    }
    if (isPair) {
        for (; matchAmount < count; matchAmount++) {
            uint32_t ch = readSurrogatePairChecked(self, direction, term->inputPosition - 2 * matchAmount);
            if (ch == errorCodePoint || !(kind == Check_Character ? ch == term->atom.patternCharacter : testCharacterClass(term->atom.characterClass, ch)) || !mayGoOn(self, matchAmount)) {
                countLetters(self, matchAmount);
                return false;
            }
        }
    } else {
        for (; matchAmount < count; matchAmount++) {
            if (check(self, kind, direction, term, term->inputPosition - matchAmount) && mayGoOn(self, matchAmount)) continue;
            self->pos = position;
            countLetters(self, matchAmount);
            return false;
        }
    }
    return countLetters(self, matchAmount);
}

ALWAYS_INLINE bool matchGreedy(Interpreter *self, Check kind, MatchDirection direction, const ByteTerm *term, uintptr_t *amount)
{
    uint32_t position = self->pos, matchAmount = 0;
    while (matchAmount < term->atom.quantityMaxCount && checkInput(self, direction, 1)) {
        if (!check(self, kind, direction, term, term->inputPosition + 1) || !mayGoOn(self, matchAmount)) {
            self->pos = position;
            break;
        }
        matchAmount++;
        position = self->pos;
    }
    *amount = matchAmount;
    return !self->stopped && countLetters(self, matchAmount);
}

/// Steps back into a term that looks at letters. Both kinds of frame have the same two words.
ALWAYS_INLINE bool backtrackLetters(Interpreter *self, Check kind, MatchDirection direction, const ByteTerm *term, DisjunctionContext *context)
{
    _Static_assert(offsetof(BackTrackInfoPatternCharacter, matchAmount) == offsetof(BackTrackInfoCharacterClass, matchAmount), "the same words");
    BackTrackInfoCharacterClass *backTrack = (BackTrackInfoCharacterClass *)(context->frame + term->frameLocation);
    switch ((QuantifierType)term->quantityType) {
    case Quantifier_FixedCount:
        if (kind == Check_CharacterClass && self->isEitherUnicodeCompilation) self->pos = (uint32_t)backTrack->begin;
        return false;
    case Quantifier_Greedy:
        if (!backTrack->matchAmount) return false;
        backTrack->matchAmount--;
        if (kind == Check_CharacterClass) uncheckCodePoint(self, direction, term->inputPosition);
        else uncheckInput(self, direction, kind == Check_Character ? lettersOf(term->atom.patternCharacter) : 1);
        return true;
    case Quantifier_NonGreedy:
        if (backTrack->matchAmount < term->atom.quantityMaxCount && checkInput(self, direction, 1)) {
            backTrack->matchAmount++;
            if (check(self, kind, direction, term, term->inputPosition + 1)) return true;
        }
        self->pos = (uint32_t)backTrack->begin;
        return false;
    }
    return false;
}

static bool tryConsumeBackReference(Interpreter *self, MatchDirection direction, uint32_t matchBegin, uint32_t matchEnd, const ByteTerm *term)
{
    uint32_t matchSize = matchEnd - matchBegin;
    if (!checkInput(self, direction, matchSize)) return false;
    for (uint32_t i = 0; i < matchSize; i++) {
        uint32_t negativeInputOffset = term->inputPosition + matchSize - i;
        uint32_t oldCh = readCodePoint(self, direction, direction == Match_Forward ? matchBegin + i : matchEnd - 1 - i), ch;
        if (oldCh != errorCodePoint && !isBMP(oldCh)) {
            ch = readSurrogatePairChecked(self, direction, negativeInputOffset);
            i++;
        } else ch = readCheckedDontAdvance(self, direction, negativeInputOffset);
        bool isSame = oldCh != errorCodePoint && ch != errorCodePoint;
        if (isSame && oldCh != ch) {
            if (!(term->flags & YarrFlag_IgnoreCase)) isSame = false;
            else if (self->isEitherUnicodeCompilation) isSame = Yarr_areUnicodeCanonicallyEquivalent(oldCh, ch);
            else if (isASCII(oldCh) || isASCII(ch)) isSame = isASCIIUpperEqual(oldCh, ch);
            else isSame = Yarr_areUCS2CanonicallyEquivalent((uint16_t)oldCh, (uint16_t)ch);
        }
        if (isSame && mayGoOn(self, i)) continue;
        countLetters(self, i);
        uncheckInput(self, direction, matchSize);
        return false;
    }
    return countLetters(self, matchSize);
}

/// The group that a reference means. False: it has no text, or an empty one, and the reference matches nothing.
ALWAYS_INLINE bool findBackReference(const Interpreter *self, const ByteTerm *term, uint32_t *matchBegin, uint32_t *matchEnd)
{
    uint32_t subpatternId = term->atom.parenIds.subpatternId;
    if (term->atom.parenIds.duplicateNamedGroupId) {
        subpatternId = self->output[self->pattern->offsetVectorBaseForNamedCaptures + term->atom.parenIds.duplicateNamedGroupId - 1];
        if (!subpatternId) return false;
    }
    *matchBegin = self->output[2 * subpatternId];
    *matchEnd = self->output[2 * subpatternId + 1];
    if (*matchEnd == offsetNoMatch || *matchBegin == offsetNoMatch) return false;
    RELEASE_ASSERT(*matchBegin <= *matchEnd);
    return *matchBegin != *matchEnd;
}

ALWAYS_INLINE bool matchBackReference(Interpreter *self, MatchDirection direction, const ByteTerm *term, DisjunctionContext *context)
{
    BackTrackInfoBackReference *backTrack = (BackTrackInfoBackReference *)(context->frame + term->frameLocation);
    backTrack->begin = self->pos;
    backTrack->matchAmount = 0;
    uint32_t matchBegin, matchEnd, matchAmount = 0;
    if (!findBackReference(self, term, &matchBegin, &matchEnd)) return true;
    switch ((QuantifierType)term->quantityType) {
    case Quantifier_FixedCount:
        for (; matchAmount < term->atom.quantityMaxCount; matchAmount++) {
            if (tryConsumeBackReference(self, direction, matchBegin, matchEnd, term) && mayGoOn(self, matchAmount)) continue;
            self->pos = (uint32_t)backTrack->begin;
            return false;
        }
        return true;
    case Quantifier_Greedy:
        while (matchAmount < term->atom.quantityMaxCount && mayGoOn(self, matchAmount) && tryConsumeBackReference(self, direction, matchBegin, matchEnd, term)) matchAmount++;
        backTrack->matchAmount = matchAmount;
        backTrack->backReferenceSize = matchEnd - matchBegin;
        return !self->stopped;
    case Quantifier_NonGreedy:
        return true;
    }
    return false;
}

/// With a name that several groups have the group can be another one than in the match: what was taken is in the frame, as in YarrJIT.
ALWAYS_INLINE bool backtrackBackReference(Interpreter *self, MatchDirection direction, const ByteTerm *term, DisjunctionContext *context)
{
    BackTrackInfoBackReference *backTrack = (BackTrackInfoBackReference *)(context->frame + term->frameLocation);
    uint32_t matchBegin, matchEnd;
    switch ((QuantifierType)term->quantityType) {
    case Quantifier_FixedCount:
        self->pos = (uint32_t)backTrack->begin;
        return false;
    case Quantifier_Greedy:
        if (!backTrack->matchAmount) return false;
        backTrack->matchAmount--;
        uncheckInput(self, direction, (uint32_t)backTrack->backReferenceSize);
        return true;
    case Quantifier_NonGreedy:
        if (backTrack->matchAmount < term->atom.quantityMaxCount && findBackReference(self, term, &matchBegin, &matchEnd) && tryConsumeBackReference(self, direction, matchBegin, matchEnd, term)) {
            backTrack->matchAmount++;
            return true;
        }
        self->pos = (uint32_t)backTrack->begin;
        return false;
    }
    return false;
}

/// The assertions share one way to look at a letter, and the letters of a look-behind one function for all kinds: both are rare, and in line they would be a third of the code.
static __attribute__((noinline)) bool isLetterOf(const Interpreter *self, const CharacterClass *characterClass, MatchDirection direction, uint32_t index)
{
    return testCharacterClass(characterClass, readCodePoint(self, direction, index));
}

ALWAYS_INLINE bool matchAssertionBOL(Interpreter *self, const ByteTerm *term)
{
    uint32_t position = positionAt(self, term->matchDirection, term->inputPosition);
    return !position || (term->flags & YarrFlag_Multiline && isLetterOf(self, self->pattern->newlineCharacterClass, Match_Backward, position - 1));
}

ALWAYS_INLINE bool matchAssertionEOL(Interpreter *self, const ByteTerm *term)
{
    uint32_t position = positionAt(self, term->matchDirection, term->inputPosition);
    return position == self->length || (term->flags & YarrFlag_Multiline && isLetterOf(self, self->pattern->newlineCharacterClass, Match_Forward, position));
}

ALWAYS_INLINE bool matchAssertionBOI(Interpreter *self, const ByteTerm *term) { return !positionAt(self, term->matchDirection, term->inputPosition); }

ALWAYS_INLINE bool matchAssertionEOI(Interpreter *self, const ByteTerm *term)
{
    uint32_t position = positionAt(self, term->matchDirection, term->inputPosition);
    if (position == self->length) return true;
    if (!term->withOptionalLineTerminator) return false;
    uint32_t ch = readCodePoint(self, Match_Forward, position);
    if (!testCharacterClass(self->pattern->newlineCharacterClass, ch)) return false;
    if (position + 1 == self->length) return true;
    return ch == '\r' && position + 2 == self->length && readCodePoint(self, Match_Forward, position + 1) == '\n';
}

ALWAYS_INLINE bool matchAssertionWordBoundary(Interpreter *self, const ByteTerm *term)
{
    uint32_t position = positionAt(self, term->matchDirection, term->inputPosition);
    const CharacterClass *boundary = term->flags & YarrFlag_IgnoreCase ? self->pattern->ignoreCaseWordcharCharacterClass : self->pattern->wordcharCharacterClass;
    bool prevIsWordchar = position && isLetterOf(self, boundary, Match_Backward, position - 1);
    bool readIsWordchar = position != self->length && isLetterOf(self, boundary, Match_Forward, position);
    return (prevIsWordchar != readIsWordchar) != term->invert;
}

/// Backwards a group is recorded end first: `isEnd` is about the order of matching.
ALWAYS_INLINE void recordGroup(Interpreter *self, const ByteTerm *term, uint32_t position, bool isEnd)
{
    self->output[2 * term->atom.parenIds.subpatternId + (isEnd != (term->matchDirection == Match_Backward))] = offsetAt(term->matchDirection, position, term->inputPosition);
}

/// Which of the groups with one name has matched, 0: none.
ALWAYS_INLINE void recordDuplicateNamedGroup(Interpreter *self, const ByteTerm *term, uint32_t subpatternId)
{
    if (term->atom.parenIds.duplicateNamedGroupId) self->output[self->pattern->offsetVectorBaseForNamedCaptures + term->atom.parenIds.duplicateNamedGroupId - 1] = subpatternId;
}

ALWAYS_INLINE void clearGroups(Interpreter *self, uint32_t first, uint32_t last)
{
    for (uint32_t subpattern = first; subpattern <= last; subpattern++) self->output[2 * subpattern] = self->output[2 * subpattern + 1] = offsetNoMatch;
    for (uint32_t i = self->pattern->offsetVectorBaseForNamedCaptures; i < self->pattern->offsetsSize; i++)
        if (self->output[i] >= first && self->output[i] <= last) self->output[i] = 0;
}

/// The next eleven skip a whole group by moving *position, the term's place.
ALWAYS_INLINE bool matchParenthesesOnceBegin(Interpreter *self, const ByteTerm **position, DisjunctionContext *context)
{
    const ByteTerm *term = *position;
    BackTrackInfoParenthesesOnce *backTrack = (BackTrackInfoParenthesesOnce *)(context->frame + term->frameLocation);
    switch ((QuantifierType)term->quantityType) {
    case Quantifier_Greedy:
        backTrack->begin = self->pos;
        break;
    case Quantifier_NonGreedy:
        backTrack->begin = notFound;
        *position += term->atom.parenthesesWidth;
        return true;
    case Quantifier_FixedCount:
        break;
    }
    if (term->capture) recordGroup(self, term, self->pos, false);
    return true;
}

ALWAYS_INLINE bool matchParenthesesOnceEnd(Interpreter *self, const ByteTerm **position, DisjunctionContext *context)
{
    const ByteTerm *term = *position;
    if (term->capture) {
        recordGroup(self, term, self->pos, true);
        recordDuplicateNamedGroup(self, term, term->atom.parenIds.subpatternId);
    }
    if (term->quantityType == Quantifier_FixedCount) return true;
    return ((BackTrackInfoParenthesesOnce *)(context->frame + term->frameLocation))->begin != self->pos;
}

ALWAYS_INLINE bool backtrackParenthesesOnceBegin(Interpreter *self, const ByteTerm **position, DisjunctionContext *context)
{
    const ByteTerm *term = *position;
    if (term->capture) {
        clearGroups(self, term->atom.parenIds.subpatternId, term->atom.parenIds.subpatternId);
        recordDuplicateNamedGroup(self, term, 0);
    }
    if (term->quantityType != Quantifier_Greedy) return false;
    ((BackTrackInfoParenthesesOnce *)(context->frame + term->frameLocation))->begin = notFound;
    *position += term->atom.parenthesesWidth;
    return true;
}

ALWAYS_INLINE bool backtrackParenthesesOnceEnd(Interpreter *self, const ByteTerm **position, DisjunctionContext *context)
{
    const ByteTerm *term = *position;
    BackTrackInfoParenthesesOnce *backTrack = (BackTrackInfoParenthesesOnce *)(context->frame + term->frameLocation);
    if (term->quantityType == Quantifier_FixedCount || backTrack->begin != notFound) return false;
    *position -= term->atom.parenthesesWidth;
    if (term->quantityType == Quantifier_Greedy) return false;
    backTrack->begin = self->pos;
    if (term->capture) recordGroup(self, term, self->pos, false);
    return true;
}

ALWAYS_INLINE bool matchParenthesesTerminalBegin(Interpreter *self, const ByteTerm **position, DisjunctionContext *context)
{
    BackTrackInfoParenthesesTerminal *backTrack = (BackTrackInfoParenthesesTerminal *)(context->frame + (*position)->frameLocation);
    backTrack->begin = backTrack->entryPosition = self->pos;
    backTrack->poolMark = poolMark(self);
    return true;
}

/// Goes back to the first term inside, not to the begin, whose stores are for the whole group. An empty turn counts only as the one that a least number of 1 demands.
ALWAYS_INLINE bool matchParenthesesTerminalEnd(Interpreter *self, const ByteTerm **position, DisjunctionContext *context)
{
    const ByteTerm *term = *position;
    BackTrackInfoParenthesesTerminal *backTrack = (BackTrackInfoParenthesesTerminal *)(context->frame + term->frameLocation);
    if (backTrack->begin == self->pos) {
        if (!term->atom.quantityMinCount || backTrack->entryPosition != self->pos) return false;
        backTrack->entryPosition = offsetNoMatch;
    }
    if (UNLIKELY(--self->stepsUntilPoll <= 0) && !YarrInterpreter_poll(self)) return false;
    rewindPool(self, backTrack->poolMark);
    backTrack->begin = self->pos;
    *position -= term->atom.parenthesesWidth;
    return true;
}

/// Nothing follows a terminal group, so a turn that failed is a good end if there was the least number of them.
ALWAYS_INLINE bool backtrackParenthesesTerminalBegin(Interpreter *self, const ByteTerm **position, DisjunctionContext *context)
{
    const ByteTerm *term = *position;
    if (term->atom.quantityMinCount && ((BackTrackInfoParenthesesTerminal *)(context->frame + term->frameLocation))->entryPosition == self->pos) return false;
    *position += term->atom.parenthesesWidth;
    return true;
}

ALWAYS_INLINE bool matchParentheticalAssertionBegin(Interpreter *self, const ByteTerm **position, DisjunctionContext *context)
{
    const ByteTerm *term = *position;
    BackTrackInfoParentheticalAssertion *backTrack = (BackTrackInfoParentheticalAssertion *)(context->frame + term->frameLocation);
    backTrack->begin = self->pos;
    backTrack->poolMark = poolMark(self);
    self->pos = positionAt(self, term->parentMatchDirection, term->inputPosition);
    return true;
}

ALWAYS_INLINE bool matchParentheticalAssertionEnd(Interpreter *self, const ByteTerm **position, DisjunctionContext *context)
{
    const ByteTerm *term = *position;
    BackTrackInfoParentheticalAssertion *backTrack = (BackTrackInfoParentheticalAssertion *)(context->frame + term->frameLocation);
    self->pos = backTrack->begin;
    rewindPool(self, backTrack->poolMark);
    if (!term->invert) return true;
    clearGroups(self, term->atom.assertionIds.firstSubpatternId, term->atom.assertionIds.lastSubpatternId);
    *position -= term->atom.parenthesesWidth;
    return false;
}

ALWAYS_INLINE bool backtrackParentheticalAssertionBegin(Interpreter *self, const ByteTerm **position, DisjunctionContext *context)
{
    const ByteTerm *term = *position;
    BackTrackInfoParentheticalAssertion *backTrack = (BackTrackInfoParentheticalAssertion *)(context->frame + term->frameLocation);
    self->pos = backTrack->begin;
    rewindPool(self, backTrack->poolMark);
    if (!term->invert) return false;
    *position += term->atom.parenthesesWidth;
    return true;
}

ALWAYS_INLINE bool backtrackParentheticalAssertionEnd(Interpreter *self, const ByteTerm **position, DisjunctionContext *context)
{
    const ByteTerm *term = *position;
    self->pos = ((BackTrackInfoParentheticalAssertion *)(context->frame + term->frameLocation))->begin;
    clearGroups(self, term->atom.assertionIds.firstSubpatternId, term->atom.assertionIds.lastSubpatternId);
    *position -= term->atom.parenthesesWidth;
    return false;
}

static JSRegExpResult matchDisjunction(Interpreter *self, const ByteDisjunction *disjunction, DisjunctionContext *context, bool btrack);

/// Repeated parentheses that take more than one turn: each has a context of its own on the memory of the match, the last one first.
static ParenthesesDisjunctionContext *allocParenthesesDisjunctionContext(Interpreter *self, const ByteTerm *term)
{
    const ByteDisjunction *disjunction = term->atom.parenthesesDisjunction;
    uint32_t numGroupWords = 2 * disjunction->numSubpatterns;
    size_t sizeOfBackup = ((size_t)numGroupWords + disjunction->numDuplicateNamedGroups) * sizeof(uint32_t);
    size_t sizeOfBegin = (sizeof(ParenthesesDisjunctionContext) + sizeOfBackup + sizeof(uintptr_t) - 1) & ~(sizeof(uintptr_t) - 1);
    ParenthesesDisjunctionContext *context = YarrInterpreter_allocate(self, sizeOfBegin + sizeof(DisjunctionContext) + disjunction->frameSize * sizeof(uintptr_t));
    if (UNLIKELY(!context)) return NULL;
    context->next = NULL;
    context->disjunctionContext = (DisjunctionContext *)(void *)((char *)context + sizeOfBegin);
    context->disjunctionContext->term = 0;
    uint32_t *groups = self->output + 2 * term->atom.parenIds.subpatternId;
    for (uint32_t i = 0; i < numGroupWords; i++) {
        context->subpatternAndGroupIdBackup[i] = groups[i];
        groups[i] = offsetNoMatch;
    }
    for (uint32_t i = 0; i < disjunction->numDuplicateNamedGroups; i++) {
        uint32_t *which = self->output + self->pattern->offsetVectorBaseForNamedCaptures + disjunction->duplicateNamedGroups[i] - 1;
        context->subpatternAndGroupIdBackup[numGroupWords + i] = *which;
        *which = 0;
    }
    return context;
}

/// resetMatches() and freeParenthesesDisjunctionContext().
static void undoParenthesesDisjunctionContext(Interpreter *self, const ByteTerm *term, ParenthesesDisjunctionContext *context)
{
    const ByteDisjunction *disjunction = term->atom.parenthesesDisjunction;
    uint32_t numGroupWords = 2 * disjunction->numSubpatterns;
    memcpy(self->output + 2 * term->atom.parenIds.subpatternId, context->subpatternAndGroupIdBackup, numGroupWords * sizeof(uint32_t));
    for (uint32_t i = 0; i < disjunction->numDuplicateNamedGroups; i++)
        self->output[self->pattern->offsetVectorBaseForNamedCaptures + disjunction->duplicateNamedGroups[i] - 1] = context->subpatternAndGroupIdBackup[numGroupWords + i];
    YarrInterpreter_free(self, context);
}

ALWAYS_INLINE void appendParenthesesDisjunctionContext(BackTrackInfoParentheses *backTrack, ParenthesesDisjunctionContext *context)
{
    context->next = backTrack->lastContext;
    backTrack->lastContext = context;
    backTrack->matchAmount++;
}

static void popParenthesesDisjunctionContext(Interpreter *self, const ByteTerm *term, BackTrackInfoParentheses *backTrack)
{
    ParenthesesDisjunctionContext *context = backTrack->lastContext;
    RELEASE_ASSERT(backTrack->matchAmount && context);
    backTrack->lastContext = context->next;
    backTrack->matchAmount--;
    undoParenthesesDisjunctionContext(self, term, context);
}

ALWAYS_INLINE void recordParenthesesMatch(Interpreter *self, const ByteTerm *term, const BackTrackInfoParentheses *backTrack)
{
    if (!backTrack->matchAmount || !term->capture) return;
    recordGroup(self, term, backTrack->lastContext->disjunctionContext->matchBegin, false);
    recordGroup(self, term, backTrack->lastContext->disjunctionContext->matchEnd, true);
    recordDuplicateNamedGroup(self, term, term->atom.parenIds.subpatternId);
}

static JSRegExpResult matchNonZeroDisjunction(Interpreter *self, const ByteDisjunction *disjunction, DisjunctionContext *context, bool btrack)
{
    JSRegExpResult result = matchDisjunction(self, disjunction, context, btrack);
    while (result == JSRegExpResult_Match && context->matchBegin == context->matchEnd) result = matchDisjunction(self, disjunction, context, true);
    return result;
}

/// The last turn tries another way. Only one above the least number has to take a letter.
static JSRegExpResult backtrackLastContext(Interpreter *self, const ByteTerm *term, const BackTrackInfoParentheses *backTrack)
{
    DisjunctionContext *context = backTrack->lastContext->disjunctionContext;
    if (backTrack->matchAmount <= term->atom.quantityMinCount) return matchDisjunction(self, term->atom.parenthesesDisjunction, context, true);
    return matchNonZeroDisjunction(self, term->atom.parenthesesDisjunction, context, true);
}

static JSRegExpResult parenthesesDoBacktrack(Interpreter *self, const ByteTerm *term, BackTrackInfoParentheses *backTrack)
{
    while (backTrack->matchAmount) {
        JSRegExpResult result = matchDisjunction(self, term->atom.parenthesesDisjunction, backTrack->lastContext->disjunctionContext, true);
        if (result == JSRegExpResult_Match) return result;
        popParenthesesDisjunctionContext(self, term, backTrack);
        if (result != JSRegExpResult_NoMatch) return result;
    }
    return JSRegExpResult_NoMatch;
}

/// One more turn. NoMatch: there is none, and nothing has changed.
static JSRegExpResult addContext(Interpreter *self, const ByteTerm *term, BackTrackInfoParentheses *backTrack, bool nonZero)
{
    ParenthesesDisjunctionContext *context = allocParenthesesDisjunctionContext(self, term);
    if (UNLIKELY(!context)) return JSRegExpResult_ErrorNoMemory;
    const ByteDisjunction *disjunctionBody = term->atom.parenthesesDisjunction;
    JSRegExpResult result = nonZero ? matchNonZeroDisjunction(self, disjunctionBody, context->disjunctionContext, false) : matchDisjunction(self, disjunctionBody, context->disjunctionContext, false);
    if (result == JSRegExpResult_Match) appendParenthesesDisjunctionContext(backTrack, context);
    else undoParenthesesDisjunctionContext(self, term, context);
    return result;
}

static JSRegExpResult refillParenthesesContextsToMinCount(Interpreter *self, const ByteTerm *term, BackTrackInfoParentheses *backTrack)
{
    while (backTrack->matchAmount < term->atom.quantityMinCount) {
        JSRegExpResult result = addContext(self, term, backTrack, false);
        if (result == JSRegExpResult_NoMatch) result = parenthesesDoBacktrack(self, term, backTrack);
        if (result != JSRegExpResult_Match) return result;
    }
    return JSRegExpResult_Match;
}

static JSRegExpResult extendParenthesesContextsToMaxCount(Interpreter *self, const ByteTerm *term, BackTrackInfoParentheses *backTrack)
{
    JSRegExpResult result = JSRegExpResult_Match;
    while (result == JSRegExpResult_Match && backTrack->matchAmount < term->atom.quantityMaxCount) result = addContext(self, term, backTrack, true);
    return result == JSRegExpResult_NoMatch ? JSRegExpResult_Match : result;
}

static JSRegExpResult matchParentheses(Interpreter *self, const ByteTerm *term, DisjunctionContext *context)
{
    BackTrackInfoParentheses *backTrack = (BackTrackInfoParentheses *)(context->frame + term->frameLocation);
    backTrack->begin = self->pos;
    backTrack->matchAmount = 0;
    backTrack->lastContext = NULL;
    JSRegExpResult result = refillParenthesesContextsToMinCount(self, term, backTrack);
    if (result != JSRegExpResult_Match) return result;
    recordParenthesesMatch(self, term, backTrack);
    if (term->quantityType != Quantifier_Greedy) return JSRegExpResult_Match;
    result = extendParenthesesContextsToMaxCount(self, term, backTrack);
    if (result == JSRegExpResult_Match) recordParenthesesMatch(self, term, backTrack);
    return result;
}

/// Greedy parentheses have tried "more" already: stepping back changes the last turn or takes it away. The others have tried "less": they first add a turn.
static JSRegExpResult backtrackParentheses(Interpreter *self, const ByteTerm *term, DisjunctionContext *context)
{
    BackTrackInfoParentheses *backTrack = (BackTrackInfoParentheses *)(context->frame + term->frameLocation);
    JSRegExpResult result = JSRegExpResult_NoMatch;
    switch ((QuantifierType)term->quantityType) {
    case Quantifier_FixedCount:
        result = parenthesesDoBacktrack(self, term, backTrack);
        if (result == JSRegExpResult_Match) result = refillParenthesesContextsToMinCount(self, term, backTrack);
        break;
    case Quantifier_Greedy:
        if (!backTrack->matchAmount) return JSRegExpResult_NoMatch;
        result = backtrackLastContext(self, term, backTrack);
        if (result != JSRegExpResult_Match) {
            popParenthesesDisjunctionContext(self, term, backTrack);
            if (result != JSRegExpResult_NoMatch) return result;
            result = JSRegExpResult_Match;
            if (backTrack->matchAmount >= term->atom.quantityMinCount) break;
            result = parenthesesDoBacktrack(self, term, backTrack);
            if (result == JSRegExpResult_Match) result = refillParenthesesContextsToMinCount(self, term, backTrack);
        }
        if (result == JSRegExpResult_Match) result = extendParenthesesContextsToMaxCount(self, term, backTrack);
        break;
    case Quantifier_NonGreedy:
        if (backTrack->matchAmount < term->atom.quantityMaxCount) result = addContext(self, term, backTrack, true);
        while (result == JSRegExpResult_NoMatch && backTrack->matchAmount) {
            result = backtrackLastContext(self, term, backTrack);
            if (result == JSRegExpResult_Match) result = refillParenthesesContextsToMinCount(self, term, backTrack);
            else popParenthesesDisjunctionContext(self, term, backTrack);
        }
        break;
    }
    if (result == JSRegExpResult_Match) recordParenthesesMatch(self, term, backTrack);
    return result;
}

/// `.*x.*`: x has been found, now its line, or everything with `s`. A search that begins in the middle of a line finds no `^` there, with `m` neither (as in Bun, WebKit does not ask).
static bool matchDotStarEnclosure(Interpreter *self, const ByteTerm *term, DisjunctionContext *context)
{
    if (term->flags & YarrFlag_DotAll) {
        if (self->startOffset && term->anchors.bol && !(term->flags & YarrFlag_Multiline)) return false;
        context->matchBegin = self->startOffset;
        context->matchEnd = self->length;
        return true;
    }
    const CharacterClass *newline = self->pattern->newlineCharacterClass;
    const CharType *input = self->input;
    uint32_t matchBegin = context->matchBegin, matchEnd = self->pos, letters = 0;
    for (; matchBegin > self->startOffset && !testCharacterClass(newline, input[matchBegin - 1]); matchBegin--)
        if (!mayGoOn(self, letters++)) return false;
    for (; matchEnd != self->length && !testCharacterClass(newline, input[matchEnd]); matchEnd++)
        if (!mayGoOn(self, letters++)) return false;
    if (!countLetters(self, letters)) return false;
    if (term->anchors.bol && matchBegin && matchBegin == self->startOffset && !testCharacterClass(newline, input[matchBegin - 1])) return false;
    if (((matchBegin && term->anchors.bol) || (matchEnd != self->length && term->anchors.eol)) && !(term->flags & YarrFlag_Multiline)) return false;
    context->matchBegin = matchBegin;
    context->matchEnd = matchEnd;
    return true;
}

typedef PRESERVE_NONE JSRegExpResult TermHandler(Interpreter *self, const ByteDisjunction *disjunction, DisjunctionContext *context, const ByteTerm *term);
static TermHandler *const matchHandlers[numberOfTermTypes], *const backtrackHandlers[numberOfTermTypes];
static TermHandler pollAndBacktrack;
#define TERM_HANDLER(name) static PRESERVE_NONE JSRegExpResult name(Interpreter *self, const ByteDisjunction *disjunction, DisjunctionContext *context, const ByteTerm *term)
#define YARR_RETURN(result) do { context->term = (int32_t)(term - disjunction->terms); return (result); } while (0)
#ifdef MUST_TAIL_CALL
#define YARR_JUMP(handler) MUST_TAIL_CALL return (handler)(self, disjunction, context, term)
#define YARR_CONTINUE_MATCHING() YARR_JUMP(matchHandlers[term->type])
#define YARR_CONTINUE_BACKTRACKING() YARR_JUMP(backtrackHandlers[term->type])
#else
enum { Continuation_Match = 2, Continuation_Backtrack = 3 };
#define YARR_JUMP(handler) return (handler)(self, disjunction, context, term)
#define YARR_CONTINUE_MATCHING() YARR_RETURN((JSRegExpResult)Continuation_Match)
#define YARR_CONTINUE_BACKTRACKING() YARR_RETURN((JSRegExpResult)Continuation_Backtrack)
#endif
#define YARR_MATCH_NEXT() do { term++; YARR_CONTINUE_MATCHING(); } while (0)
#define YARR_BACKTRACK() do { term--; if (UNLIKELY(--self->stepsUntilPoll <= 0)) YARR_JUMP(pollAndBacktrack); YARR_CONTINUE_BACKTRACKING(); } while (0)

TERM_HANDLER(pollAndBacktrack)
{
    if (!YarrInterpreter_poll(self)) YARR_RETURN((JSRegExpResult)self->stopped);
    YARR_CONTINUE_BACKTRACKING();
}

TERM_HANDLER(matchNext) { YARR_MATCH_NEXT(); }
TERM_HANDLER(backtrackPrevious) { YARR_BACKTRACK(); }
TERM_HANDLER(unreachableTerm)
{
    (void)self; (void)disjunction; (void)context; (void)term;
    __builtin_trap();
}

#define MATCH_NEXT_OR_BACKTRACK(name, condition) TERM_HANDLER(name) { if (condition) YARR_MATCH_NEXT(); YARR_BACKTRACK(); }
MATCH_NEXT_OR_BACKTRACK(matchBOL, matchAssertionBOL(self, term))
MATCH_NEXT_OR_BACKTRACK(matchEOL, matchAssertionEOL(self, term))
MATCH_NEXT_OR_BACKTRACK(matchBOI, matchAssertionBOI(self, term))
MATCH_NEXT_OR_BACKTRACK(matchEOI, matchAssertionEOI(self, term))
MATCH_NEXT_OR_BACKTRACK(matchWordBoundary, matchAssertionWordBoundary(self, term))
MATCH_NEXT_OR_BACKTRACK(matchBackReferenceForward, matchBackReference(self, Match_Forward, term, context))
MATCH_NEXT_OR_BACKTRACK(matchBackReferenceBackward, matchBackReference(self, Match_Backward, term, context))
MATCH_NEXT_OR_BACKTRACK(backtrackBackReferenceForward, backtrackBackReference(self, Match_Forward, term, context))
MATCH_NEXT_OR_BACKTRACK(backtrackBackReferenceBackward, backtrackBackReference(self, Match_Backward, term, context))
MATCH_NEXT_OR_BACKTRACK(matchOnceBegin, matchParenthesesOnceBegin(self, &term, context))
MATCH_NEXT_OR_BACKTRACK(matchOnceEnd, matchParenthesesOnceEnd(self, &term, context))
MATCH_NEXT_OR_BACKTRACK(backtrackOnceBegin, backtrackParenthesesOnceBegin(self, &term, context))
MATCH_NEXT_OR_BACKTRACK(backtrackOnceEnd, backtrackParenthesesOnceEnd(self, &term, context))
MATCH_NEXT_OR_BACKTRACK(matchTerminalBegin, matchParenthesesTerminalBegin(self, &term, context))
MATCH_NEXT_OR_BACKTRACK(matchTerminalEnd, matchParenthesesTerminalEnd(self, &term, context))
MATCH_NEXT_OR_BACKTRACK(backtrackTerminalBegin, backtrackParenthesesTerminalBegin(self, &term, context))
MATCH_NEXT_OR_BACKTRACK(matchAssertionBegin, matchParentheticalAssertionBegin(self, &term, context))
MATCH_NEXT_OR_BACKTRACK(matchAssertionEnd, matchParentheticalAssertionEnd(self, &term, context))
MATCH_NEXT_OR_BACKTRACK(backtrackAssertionBegin, backtrackParentheticalAssertionBegin(self, &term, context))
MATCH_NEXT_OR_BACKTRACK(backtrackAssertionEnd, backtrackParentheticalAssertionEnd(self, &term, context))
MATCH_NEXT_OR_BACKTRACK(matchCheckInput, checkInput(self, term->matchDirection, term->checkInputCount))

static __attribute__((noinline)) bool matchFixedCountBackward(Interpreter *self, Check kind, const ByteTerm *term) { return matchFixedCount(self, kind, Match_Backward, term); }
static __attribute__((noinline)) bool backtrackLettersBackward(Interpreter *self, Check kind, const ByteTerm *term, DisjunctionContext *context) { return backtrackLetters(self, kind, Match_Backward, term, context); }
static __attribute__((noinline)) bool matchGreedyBackward(Interpreter *self, Check kind, const ByteTerm *term, uintptr_t *amount) { return matchGreedy(self, kind, Match_Backward, term, amount); }
#define matchFixedCountForward(self, kind, term) matchFixedCount(self, kind, Match_Forward, term)
#define backtrackLettersForward(self, kind, term, context) backtrackLetters(self, kind, Match_Forward, term, context)
#define matchGreedyForward(self, kind, term, amount) matchGreedy(self, kind, Match_Forward, term, amount)

/// The handlers for letters, by what is looked at and the direction. Those with one count and those with a fixed one are the same.
#define LETTER_HANDLERS(name, kind, direction) \
    MATCH_NEXT_OR_BACKTRACK(match##name##Fixed##direction, matchFixedCount##direction(self, kind, term)) \
    MATCH_NEXT_OR_BACKTRACK(backtrack##name##direction, backtrackLetters##direction(self, kind, term, context)) \
    TERM_HANDLER(match##name##Greedy##direction) \
    { \
        if (UNLIKELY(!matchGreedy##direction(self, kind, term, &((BackTrackInfoPatternCharacter *)(context->frame + term->frameLocation))->matchAmount))) YARR_RETURN((JSRegExpResult)self->stopped); \
        YARR_MATCH_NEXT(); \
    }
LETTER_HANDLERS(PatternCharacter, Check_Character, Forward)
LETTER_HANDLERS(PatternCharacter, Check_Character, Backward)
LETTER_HANDLERS(PatternCasedCharacter, Check_CasedCharacter, Forward)
LETTER_HANDLERS(PatternCasedCharacter, Check_CasedCharacter, Backward)
LETTER_HANDLERS(CharacterClass, Check_CharacterClass, Forward)
LETTER_HANDLERS(CharacterClass, Check_CharacterClass, Backward)

TERM_HANDLER(matchNonGreedy)
{
    BackTrackInfoPatternCharacter *backTrack = (BackTrackInfoPatternCharacter *)(context->frame + term->frameLocation);
    backTrack->begin = self->pos;
    backTrack->matchAmount = 0;
    YARR_MATCH_NEXT();
}

#define CHARACTER_CLASS_HANDLER(direction) \
    TERM_HANDLER(matchCharacterClass##direction) \
    { \
        switch ((QuantifierType)term->quantityType) { \
        case Quantifier_FixedCount: \
            if (self->isEitherUnicodeCompilation) ((BackTrackInfoCharacterClass *)(context->frame + term->frameLocation))->begin = self->pos; \
            YARR_JUMP(matchCharacterClassFixed##direction); \
        case Quantifier_Greedy: \
            YARR_JUMP(matchCharacterClassGreedy##direction); \
        case Quantifier_NonGreedy: \
            YARR_JUMP(matchNonGreedy); \
        } \
        YARR_JUMP(unreachableTerm); \
    }
CHARACTER_CLASS_HANDLER(Forward)
CHARACTER_CLASS_HANDLER(Backward)

/// The end of an alternative of the body, and of parentheses that take more than one turn.
TERM_HANDLER(matchEnd)
{
    context->matchEnd = self->pos;
    YARR_RETURN(JSRegExpResult_Match);
}

TERM_HANDLER(matchAlternativeEnd)
{
    int32_t offset = term->alternative.end;
    ((BackTrackInfoAlternative *)(context->frame + term->frameLocation))->offset = (uintptr_t)offset;
    term += offset;
    YARR_MATCH_NEXT();
}

TERM_HANDLER(matchParenthesesSubpattern)
{
    JSRegExpResult result = matchParentheses(self, term, context);
    if (result == JSRegExpResult_Match) YARR_MATCH_NEXT();
    if (result != JSRegExpResult_NoMatch) YARR_RETURN(result);
    YARR_BACKTRACK();
}

TERM_HANDLER(backtrackParenthesesSubpattern)
{
    JSRegExpResult result = backtrackParentheses(self, term, context);
    if (result == JSRegExpResult_Match) YARR_MATCH_NEXT();
    if (result != JSRegExpResult_NoMatch) YARR_RETURN(result);
    YARR_BACKTRACK();
}

TERM_HANDLER(matchDotStarEnclosureTerm)
{
    if (matchDotStarEnclosure(self, term, context)) YARR_RETURN(JSRegExpResult_Match);
    YARR_BACKTRACK();
}

TERM_HANDLER(backtrackSubpatternBegin)
{
    (void)self;
    YARR_RETURN(JSRegExpResult_NoMatch);
}

/// No alternative is left: the match begins at the next letter, without those that can only begin at the start. With `u` and `v` the next letter is behind the whole pair, as in Bun and in the
/// standard; WebKit's interpreter tries the middle of a pair, where /\B/u matches.
TERM_HANDLER(backtrackBodyAlternative)
{
    int32_t offset = term->alternative.next;
    term += offset;
    if (offset > 0) YARR_MATCH_NEXT();
    if (self->pos == self->length || self->pattern->flags & YarrFlag_Sticky) YARR_RETURN(JSRegExpResult_NoMatch);
    self->pos++;
    if (sizeof(CharType) == 2 && self->decodeSurrogatePairs && self->pos < self->length && isTrail(((const CharType *)self->input)[self->pos]) && isLead(((const CharType *)self->input)[self->pos - 1])) self->pos++;
    context->matchBegin = self->pos;
    while (term->alternative.onceThrough) {
        int32_t next = term->alternative.next;
        if (next <= 0) YARR_RETURN(JSRegExpResult_NoMatch);
        term += next;
    }
    YARR_MATCH_NEXT();
}

TERM_HANDLER(backtrackAlternative)
{
    int32_t offset = term->alternative.next;
    term += offset;
    if (offset > 0) YARR_MATCH_NEXT();
    YARR_BACKTRACK();
}

TERM_HANDLER(backtrackAlternativeEnd)
{
    term -= ((BackTrackInfoAlternative *)(context->frame + term->frameLocation))->offset;
    YARR_BACKTRACK();
}

TERM_HANDLER(backtrackCheckInput)
{
    uncheckInput(self, term->matchDirection, term->checkInputCount);
    YARR_BACKTRACK();
}

/// matchHandlerFor() and backtrackHandlerFor().
#define LETTERS(name, direction, suffix) [ByteTerm_##name##Once##suffix] = match##name##Fixed##direction, [ByteTerm_##name##Fixed##suffix] = match##name##Fixed##direction, \
    [ByteTerm_##name##Greedy##suffix] = match##name##Greedy##direction, [ByteTerm_##name##NonGreedy##suffix] = matchNonGreedy
static TermHandler *const matchHandlers[numberOfTermTypes] = {
    [ByteTerm_BodyAlternativeBegin] = matchNext, [ByteTerm_BodyAlternativeDisjunction] = matchEnd, [ByteTerm_BodyAlternativeEnd] = matchEnd,
    [ByteTerm_AlternativeBegin] = matchNext, [ByteTerm_AlternativeDisjunction] = matchAlternativeEnd, [ByteTerm_AlternativeEnd] = matchAlternativeEnd,
    [ByteTerm_SubpatternBegin] = matchNext, [ByteTerm_SubpatternEnd] = matchEnd,
    [ByteTerm_AssertionBOL] = matchBOL, [ByteTerm_AssertionEOL] = matchEOL, [ByteTerm_AssertionBOI] = matchBOI, [ByteTerm_AssertionEOI] = matchEOI,
    [ByteTerm_AssertionWordBoundary] = matchWordBoundary,
    LETTERS(PatternCharacter, Forward, ), LETTERS(PatternCharacter, Backward, Backward), LETTERS(PatternCasedCharacter, Forward, ), LETTERS(PatternCasedCharacter, Backward, Backward),
    [ByteTerm_CharacterClass] = matchCharacterClassForward, [ByteTerm_CharacterClassBackward] = matchCharacterClassBackward,
    [ByteTerm_BackReference] = matchBackReferenceForward, [ByteTerm_BackReferenceBackward] = matchBackReferenceBackward,
    [ByteTerm_ParenthesesSubpattern] = matchParenthesesSubpattern,
    [ByteTerm_ParenthesesSubpatternOnceBegin] = matchOnceBegin, [ByteTerm_ParenthesesSubpatternOnceEnd] = matchOnceEnd,
    [ByteTerm_ParenthesesSubpatternTerminalBegin] = matchTerminalBegin, [ByteTerm_ParenthesesSubpatternTerminalEnd] = matchTerminalEnd,
    [ByteTerm_ParentheticalAssertionBegin] = matchAssertionBegin, [ByteTerm_ParentheticalAssertionEnd] = matchAssertionEnd,
    [ByteTerm_CheckInput] = matchCheckInput, [ByteTerm_DotStarEnclosure] = matchDotStarEnclosureTerm,
};
#undef LETTERS
#define LETTERS(name, direction, suffix) [ByteTerm_##name##Once##suffix] = backtrack##name##direction, [ByteTerm_##name##Fixed##suffix] = backtrack##name##direction, \
    [ByteTerm_##name##Greedy##suffix] = backtrack##name##direction, [ByteTerm_##name##NonGreedy##suffix] = backtrack##name##direction
static TermHandler *const backtrackHandlers[numberOfTermTypes] = {
    [ByteTerm_BodyAlternativeBegin] = backtrackBodyAlternative, [ByteTerm_BodyAlternativeDisjunction] = backtrackBodyAlternative, [ByteTerm_BodyAlternativeEnd] = unreachableTerm,
    [ByteTerm_AlternativeBegin] = backtrackAlternative, [ByteTerm_AlternativeDisjunction] = backtrackAlternative, [ByteTerm_AlternativeEnd] = backtrackAlternativeEnd,
    [ByteTerm_SubpatternBegin] = backtrackSubpatternBegin, [ByteTerm_SubpatternEnd] = unreachableTerm,
    [ByteTerm_AssertionBOL] = backtrackPrevious, [ByteTerm_AssertionEOL] = backtrackPrevious, [ByteTerm_AssertionBOI] = backtrackPrevious, [ByteTerm_AssertionEOI] = backtrackPrevious,
    [ByteTerm_AssertionWordBoundary] = backtrackPrevious,
    LETTERS(PatternCharacter, Forward, ), LETTERS(PatternCharacter, Backward, Backward), LETTERS(PatternCasedCharacter, Forward, ), LETTERS(PatternCasedCharacter, Backward, Backward),
    [ByteTerm_CharacterClass] = backtrackCharacterClassForward, [ByteTerm_CharacterClassBackward] = backtrackCharacterClassBackward,
    [ByteTerm_BackReference] = backtrackBackReferenceForward, [ByteTerm_BackReferenceBackward] = backtrackBackReferenceBackward,
    [ByteTerm_ParenthesesSubpattern] = backtrackParenthesesSubpattern,
    [ByteTerm_ParenthesesSubpatternOnceBegin] = backtrackOnceBegin, [ByteTerm_ParenthesesSubpatternOnceEnd] = backtrackOnceEnd,
    [ByteTerm_ParenthesesSubpatternTerminalBegin] = backtrackTerminalBegin, [ByteTerm_ParenthesesSubpatternTerminalEnd] = unreachableTerm,
    [ByteTerm_ParentheticalAssertionBegin] = backtrackAssertionBegin, [ByteTerm_ParentheticalAssertionEnd] = backtrackAssertionEnd,
    [ByteTerm_CheckInput] = backtrackCheckInput, [ByteTerm_DotStarEnclosure] = unreachableTerm,
};

/// `btrack`: the disjunction has matched before, and `context` knows where it ended.
static JSRegExpResult matchDisjunction(Interpreter *self, const ByteDisjunction *disjunction, DisjunctionContext *context, bool btrack)
{
    if (UNLIKELY((const char *)__builtin_frame_address(0) <= self->stackLimit)) return JSRegExpResult_ErrorNoMemory;
    if (UNLIKELY(self->remainingMatchCount && !--self->remainingMatchCount)) return JSRegExpResult_ErrorHitLimit;
    if (UNLIKELY(--self->stepsUntilPoll <= 0) && !YarrInterpreter_poll(self)) return (JSRegExpResult)self->stopped;
    if (!btrack) context->matchBegin = self->pos;
    const ByteTerm *term = disjunction->terms + (btrack ? context->term - 1 : 0);
    JSRegExpResult result = (btrack ? backtrackHandlers : matchHandlers)[term->type](self, disjunction, context, term);
#ifndef MUST_TAIL_CALL
    while (result >= (JSRegExpResult)Continuation_Match) {
        term = disjunction->terms + context->term;
        result = (result == (JSRegExpResult)Continuation_Match ? matchHandlers : backtrackHandlers)[term->type](self, disjunction, context, term);
    }
#endif
    return result;
}

JSRegExpResult YarrInterpreter_matchBody(YarrInterpreter *self, DisjunctionContext *context) { return matchDisjunction(self, self->pattern->body, context, false); }
