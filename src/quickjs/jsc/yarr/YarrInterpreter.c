/// Yarr's interpreter: the compiler from the tree to bytecode with one term each, and what both widths of the matcher share. After yarr/YarrInterpreter.h and yarr/YarrInterpreter.cpp (BSD, two clauses;
/// Copyright (C) 2009-2025 Apple Inc., Copyright (C) 2010 Peter Varga, University of Szeged) and wtf/BumpPointerAllocator.h (BSD, two clauses; Copyright (C) 2010 Apple Inc.).
///
/// Four things differ. The bytecode is one block that needs neither the tree nor its arena. A match may be stopped, and the interpreter has no limit of steps on the thread of the runtime (departures D1
/// and D2). Both words of every group are cleared before a match: JavaScriptCore clears the first, and a reference inside of its own group then reads what the match before has left. And the first pool of
/// memory lies on the stack.
#include "YarrInterpreter.h"
#include <stdlib.h>

#if defined(__has_feature)
#if __has_feature(address_sanitizer)
#include <sanitizer/asan_interface.h>
#endif
#endif
#ifndef ASAN_POISON_MEMORY_REGION
#define ASAN_POISON_MEMORY_REGION(p, size) ((void)(p), (void)(size))
#define ASAN_UNPOISON_MEMORY_REGION(p, size) ((void)(p), (void)(size))
#endif

__attribute__((weak)) void *Yarr_allocateNative(VM *vm, size_t size) { (void)vm; return malloc(size); }
__attribute__((weak)) void Yarr_freeNative(VM *vm, void *data) { (void)vm; free(data); }
__attribute__((weak)) bool Yarr_serveStop(VM *vm) { (void)vm; return false; }

/// A ByteDisjunction while it grows. `finished`: its place in the block.
typedef struct Disjunction { Vector(ByteTerm) terms; CharacterVector duplicateNamedGroups; uint32_t numSubpatterns, frameSize; ByteDisjunction *finished; } Disjunction;
typedef struct ParenthesesStackEntry { uint32_t beginTerm, savedAlternativeIndex; } ParenthesesStackEntry;
typedef struct ByteCompiler {
    YarrPattern *pattern;
    Arena *arena;
    const char *stackLimit;
    Disjunction *bodyDisjunction;
    uint32_t currentAlternativeIndex;
    Vector(ParenthesesStackEntry) parenthesesStack;
    Vector(Disjunction *) allParenthesesInfo;
} ByteCompiler;

static bool isEitherUnicode(uint8_t flags) { return flags & (YarrFlag_Unicode | YarrFlag_UnicodeSets); }
static bool isASCIIAlpha(uint32_t ch) { return (ch | 32) - 'a' < 26; }
static uint32_t duplicateNamedGroup(const YarrPattern *pattern, uint32_t subpatternId) { return pattern->numDuplicateNamedCaptureGroups ? pattern->duplicateNamedGroupForSubpatternId[subpatternId] : 0; }

/// The new term has nothing set but these; its address holds until the next one.
static ByteTerm *append(ByteCompiler *c, ByteTermType type, uint8_t flags, MatchDirection matchDirection, uint32_t inputPosition, uint32_t frameLocation)
{
    Vector_append(c->arena, &c->bodyDisjunction->terms, (ByteTerm){ .type = (uint8_t)type, .flags = flags, .matchDirection = (uint8_t)matchDirection, .inputPosition = inputPosition, .frameLocation = frameLocation });
    return &Vector_last(&c->bodyDisjunction->terms);
}

static void setQuantity(ByteTerm *term, QuantifierType quantityType, uint32_t quantityMinCount, uint32_t quantityMaxCount)
{
    term->quantityType = (uint8_t)quantityType;
    term->atom.quantityMinCount = quantityMinCount;
    term->atom.quantityMaxCount = quantityMaxCount;
}

/// With `i` only the letters of ASCII have a second one here: the tree has made classes of the others.
static void atomPatternCharacter(ByteCompiler *c, const PatternTerm *term, MatchDirection matchDirection, uint32_t inputPosition)
{
    uint32_t ch = term->patternCharacter, count = term->quantityMaxCount;
    QuantifierType quantityType = term->quantityType;
    bool isCased = term->currentFlags & YarrFlag_IgnoreCase && isASCIIAlpha(ch);
    uint32_t kind = quantityType == Quantifier_NonGreedy ? 3 : quantityType == Quantifier_Greedy ? 2 : count != 1;
    ByteTermType first = isCased ? matchDirection == Match_Forward ? ByteTerm_PatternCasedCharacterOnce : ByteTerm_PatternCasedCharacterOnceBackward
        : matchDirection == Match_Forward ? ByteTerm_PatternCharacterOnce : ByteTerm_PatternCharacterOnceBackward;
    ByteTerm *byteTerm = append(c, (ByteTermType)(first + kind), term->currentFlags, matchDirection, inputPosition, term->frameLocation);
    if (isCased) byteTerm->atom.casedCharacter.lo = ch | 32, byteTerm->atom.casedCharacter.hi = ch & ~32u;
    else byteTerm->atom.patternCharacter = ch;
    setQuantity(byteTerm, quantityType, quantityType == Quantifier_FixedCount ? count : 0, count);
}

static void atomCharacterClass(ByteCompiler *c, const PatternTerm *term, MatchDirection matchDirection, uint32_t inputPosition)
{
    ByteTerm *byteTerm = append(c, matchDirection == Match_Forward ? ByteTerm_CharacterClass : ByteTerm_CharacterClassBackward, term->currentFlags, matchDirection, inputPosition, term->frameLocation);
    byteTerm->atom.characterClass = term->characterClass;
    byteTerm->invert = term->invert;
    setQuantity(byteTerm, term->quantityType, term->quantityType == Quantifier_FixedCount ? term->quantityMaxCount : 0, term->quantityMaxCount);
}

static void atomBackReference(ByteCompiler *c, const PatternTerm *term, MatchDirection matchDirection, uint32_t inputPosition)
{
    ByteTerm *byteTerm = append(c, matchDirection == Match_Forward ? ByteTerm_BackReference : ByteTerm_BackReferenceBackward, term->currentFlags, matchDirection, inputPosition, term->frameLocation);
    byteTerm->atom.parenIds.subpatternId = term->backReferenceSubpatternId;
    if (term->type == Term_NamedBackReference) byteTerm->atom.parenIds.duplicateNamedGroupId = duplicateNamedGroup(c->pattern, term->backReferenceSubpatternId);
    setQuantity(byteTerm, term->quantityType, 1, term->quantityMaxCount);
}

/// The begin of parentheses and of an assertion, with the begin of their first alternative.
static ByteTerm *atomParenthesesBegin(ByteCompiler *c, ByteTermType type, uint32_t subpatternId, MatchDirection matchDirection, bool capture, uint32_t inputPosition, uint32_t frameLocation, uint32_t alternativeFrameLocation)
{
    uint32_t beginTerm = c->bodyDisjunction->terms.size;
    append(c, type, c->pattern->flags, matchDirection, inputPosition, frameLocation);
    append(c, ByteTerm_AlternativeBegin, c->pattern->flags, Match_Forward, 0, alternativeFrameLocation);
    Vector_append(c->arena, &c->parenthesesStack, (ParenthesesStackEntry){ beginTerm, c->currentAlternativeIndex });
    c->currentAlternativeIndex = beginTerm + 1;
    ByteTerm *term = &c->bodyDisjunction->terms.data[beginTerm];
    term->atom.parenIds.subpatternId = subpatternId;
    term->capture = capture;
    setQuantity(term, Quantifier_FixedCount, 1, 1);
    return term;
}

static void removeTerm(Disjunction *disjunction, uint32_t place)
{
    memmove(disjunction->terms.data + place, disjunction->terms.data + place + 1, (disjunction->terms.size - place - 1) * sizeof(ByteTerm));
    disjunction->terms.size--;
}

/// Tells each alternative how far the end is, and the last one how far the first. A single alternative inside of parentheses needs no begin.
static void closeAlternative(ByteCompiler *c, uint32_t beginTerm, ByteTermType endType)
{
    Disjunction *disjunction = c->bodyDisjunction;
    ByteTerm *terms = disjunction->terms.data;
    uint32_t origBeginTerm = beginTerm, endIndex = disjunction->terms.size, frameLocation = terms[beginTerm].frameLocation;
    if (endType == ByteTerm_AlternativeEnd && !terms[beginTerm].alternative.next) {
        removeTerm(disjunction, beginTerm);
        return;
    }
    while (terms[beginTerm].alternative.next) {
        beginTerm += (uint32_t)terms[beginTerm].alternative.next;
        terms[beginTerm].alternative.end = (int32_t)(endIndex - beginTerm);
        terms[beginTerm].frameLocation = frameLocation;
    }
    terms[beginTerm].alternative.next = (int32_t)(origBeginTerm - beginTerm);
    append(c, endType, c->pattern->flags, Match_Forward, 0, frameLocation);
}

static uint32_t popParenthesesStack(ByteCompiler *c)
{
    ParenthesesStackEntry entry = Vector_takeLast(&c->parenthesesStack);
    c->currentAlternativeIndex = entry.savedAlternativeIndex;
    closeAlternative(c, entry.beginTerm + 1, ByteTerm_AlternativeEnd);
    return entry.beginTerm;
}

static void atomParentheticalAssertionEnd(ByteCompiler *c, const PatternTerm *term)
{
    uint32_t beginTerm = popParenthesesStack(c), endTerm = c->bodyDisjunction->terms.size;
    append(c, ByteTerm_ParentheticalAssertionEnd, c->pattern->flags, (MatchDirection)c->bodyDisjunction->terms.data[beginTerm].matchDirection, 0, term->frameLocation);
    ByteTerm *begin = &c->bodyDisjunction->terms.data[beginTerm], *end = &c->bodyDisjunction->terms.data[endTerm];
    end->invert = begin->invert;
    end->atom.assertionIds.firstSubpatternId = begin->atom.assertionIds.firstSubpatternId;
    end->atom.assertionIds.lastSubpatternId = term->parentheses.lastSubpatternId;
    begin->atom.parenthesesWidth = end->atom.parenthesesWidth = endTerm - beginTerm;
    setQuantity(begin, term->quantityType, 1, term->quantityMaxCount);
    setQuantity(end, term->quantityType, 1, term->quantityMaxCount);
}

/// Parentheses that take more than one turn: their terms move into a disjunction of their own, and one term stays.
static void atomParenthesesSubpatternEnd(ByteCompiler *c, const PatternTerm *term, uint32_t inputPosition)
{
    uint32_t beginTerm = popParenthesesStack(c), endTerm = c->bodyDisjunction->terms.size, firstTermInParentheses = beginTerm + 1;
    uint32_t subpatternId = term->parentheses.subpatternId;
    Disjunction *outer = c->bodyDisjunction, *inner = Arena_allocate(c->arena, sizeof *inner);
    inner->numSubpatterns = term->parentheses.lastSubpatternId - subpatternId + 1;
    inner->frameSize = term->parentheses.disjunction->callFrameSize;
    for (uint32_t i = 0; i < inner->numSubpatterns; i++) {
        uint32_t group = duplicateNamedGroup(c->pattern, subpatternId + i);
        bool isNew = group;
        Vector_for(&inner->duplicateNamedGroups, k) isNew &= inner->duplicateNamedGroups.data[k] != group;
        if (isNew) Vector_append(c->arena, &inner->duplicateNamedGroups, group);
    }
    Vector_reserve(c->arena, &inner->terms, endTerm - firstTermInParentheses + 2);
    c->bodyDisjunction = inner;
    append(c, ByteTerm_SubpatternBegin, c->pattern->flags, Match_Forward, 0, 0);
    memcpy(inner->terms.data + 1, outer->terms.data + firstTermInParentheses, (endTerm - firstTermInParentheses) * sizeof(ByteTerm));
    inner->terms.size += endTerm - firstTermInParentheses;
    append(c, ByteTerm_SubpatternEnd, c->pattern->flags, Match_Forward, 0, 0);
    c->bodyDisjunction = outer;
    Vector_append(c->arena, &c->allParenthesesInfo, inner);
    Vector_shrink(&outer->terms, firstTermInParentheses);
    ByteTerm *parentheses = &outer->terms.data[beginTerm];
    parentheses->type = ByteTerm_ParenthesesSubpattern;
    parentheses->inputPosition = inputPosition;
    parentheses->atom.parenthesesDisjunction = (ByteDisjunction *)(void *)inner;
    if (parentheses->capture) parentheses->atom.parenIds.duplicateNamedGroupId = duplicateNamedGroup(c->pattern, subpatternId);
    setQuantity(parentheses, term->quantityType, term->quantityMinCount, term->quantityMaxCount);
}

/// atomParenthesesOnceEnd() and atomParenthesesTerminalEnd().
static void atomParenthesesEnd(ByteCompiler *c, ByteTermType type, const PatternTerm *term, uint32_t inputPosition)
{
    uint32_t beginTerm = popParenthesesStack(c), endTerm = c->bodyDisjunction->terms.size;
    append(c, type, c->pattern->flags, (MatchDirection)c->bodyDisjunction->terms.data[beginTerm].matchDirection, inputPosition, term->frameLocation);
    ByteTerm *begin = &c->bodyDisjunction->terms.data[beginTerm], *end = &c->bodyDisjunction->terms.data[endTerm];
    end->capture = begin->capture;
    end->atom.parenIds.subpatternId = begin->atom.parenIds.subpatternId;
    if (begin->capture) begin->atom.parenIds.duplicateNamedGroupId = end->atom.parenIds.duplicateNamedGroupId = duplicateNamedGroup(c->pattern, begin->atom.parenIds.subpatternId);
    begin->atom.parenthesesWidth = end->atom.parenthesesWidth = endTerm - beginTerm;
    setQuantity(begin, term->quantityType, term->quantityMinCount, term->quantityMaxCount);
    setQuantity(end, term->quantityType, term->quantityMinCount, term->quantityMaxCount);
}

/// alternativeBodyDisjunction() and alternativeDisjunction().
static void alternativeDisjunction(ByteCompiler *c, ByteTermType type, bool onceThrough)
{
    uint32_t newAlternativeIndex = c->bodyDisjunction->terms.size;
    c->bodyDisjunction->terms.data[c->currentAlternativeIndex].alternative.next = (int32_t)(newAlternativeIndex - c->currentAlternativeIndex);
    append(c, type, c->pattern->flags, Match_Forward, 0, 0)->alternative.onceThrough = onceThrough;
    c->currentAlternativeIndex = newAlternativeIndex;
}

static YarrErrorCode emitDisjunction(ByteCompiler *c, PatternDisjunction *disjunction, uint32_t inputCountAlreadyChecked, uint32_t parenthesesInputCountAlreadyChecked, MatchDirection matchDirection)
{
    if ((const char *)__builtin_frame_address(0) <= c->stackLimit) return YarrError_TooManyDisjunctions;
    Vector_for(&disjunction->alternatives, alt) {
        PatternAlternative *alternative = disjunction->alternatives.data[alt];
        uint32_t currentCountAlreadyChecked = inputCountAlreadyChecked, countToCheck = alternative->minimumSize - parenthesesInputCountAlreadyChecked;
        if (alt) alternativeDisjunction(c, disjunction == c->pattern->body ? ByteTerm_BodyAlternativeDisjunction : ByteTerm_AlternativeDisjunction, disjunction == c->pattern->body && alternative->onceThrough);
        if (countToCheck) {
            append(c, ByteTerm_CheckInput, 0, matchDirection, 0, 0)->checkInputCount = countToCheck;
            if (__builtin_add_overflow(currentCountAlreadyChecked, countToCheck, &currentCountAlreadyChecked)) return YarrError_OffsetTooLarge;
        }
        Vector_for(&alternative->terms, i) {
            const PatternTerm *term = &alternative->terms.data[i];
            uint32_t inputPosition = currentCountAlreadyChecked - term->inputPosition, disjunctionAlreadyCheckedCount = 0, alternativeFrameLocation = term->frameLocation;
            bool isReal = term->type != Term_DotStarEnclosure && term->type != Term_NumberedForwardReference && term->type != Term_NamedForwardReference;
            if (isReal && term->inputPosition > currentCountAlreadyChecked) return YarrError_OffsetTooLarge;
            YarrErrorCode error = YarrError_NoError;
            switch ((PatternTermType)term->type) {
            case Term_AssertionBOL: append(c, ByteTerm_AssertionBOL, term->currentFlags, matchDirection, inputPosition, 0); break;
            case Term_AssertionEOL: append(c, ByteTerm_AssertionEOL, term->currentFlags, matchDirection, inputPosition, 0); break;
            case Term_AssertionBOI: append(c, ByteTerm_AssertionBOI, term->currentFlags, matchDirection, inputPosition, 0); break;
            case Term_AssertionEOI: append(c, ByteTerm_AssertionEOI, term->currentFlags, matchDirection, inputPosition, 0)->withOptionalLineTerminator = term->withOptionalLineTerminator; break;
            case Term_AssertionWordBoundary: append(c, ByteTerm_AssertionWordBoundary, term->currentFlags, matchDirection, inputPosition, 0)->invert = term->invert; break;
            case Term_PatternCharacter: atomPatternCharacter(c, term, matchDirection, inputPosition); break;
            case Term_CharacterClass: atomCharacterClass(c, term, matchDirection, inputPosition); break;
            case Term_NumberedBackReference:
            case Term_NamedBackReference: atomBackReference(c, term, matchDirection, inputPosition); break;
            case Term_NumberedForwardReference:
            case Term_NamedForwardReference: break;
            case Term_ParenthesesSubpattern:
                if (term->quantityMaxCount == 1 && !term->parentheses.isCopy) {
                    if (term->quantityType == Quantifier_FixedCount) disjunctionAlreadyCheckedCount = term->parentheses.disjunction->minimumSize;
                    else alternativeFrameLocation += YarrStackSpaceForBackTrackInfoParenthesesOnce;
                    atomParenthesesBegin(c, ByteTerm_ParenthesesSubpatternOnceBegin, term->parentheses.subpatternId, matchDirection, term->capture, disjunctionAlreadyCheckedCount + inputPosition, term->frameLocation,
                        alternativeFrameLocation);
                    error = emitDisjunction(c, term->parentheses.disjunction, currentCountAlreadyChecked, disjunctionAlreadyCheckedCount, matchDirection);
                    if (!error) atomParenthesesEnd(c, ByteTerm_ParenthesesSubpatternOnceEnd, term, inputPosition);
                } else if (term->parentheses.isTerminal) {
                    atomParenthesesBegin(c, ByteTerm_ParenthesesSubpatternTerminalBegin, term->parentheses.subpatternId, matchDirection, term->capture, inputPosition, term->frameLocation,
                        term->frameLocation + YarrStackSpaceForBackTrackInfoParenthesesTerminal);
                    error = emitDisjunction(c, term->parentheses.disjunction, currentCountAlreadyChecked, 0, matchDirection);
                    if (!error) atomParenthesesEnd(c, ByteTerm_ParenthesesSubpatternTerminalEnd, term, inputPosition);
                } else {
                    atomParenthesesBegin(c, ByteTerm_ParenthesesSubpatternOnceBegin, term->parentheses.subpatternId, matchDirection, term->capture, inputPosition, term->frameLocation, 0);
                    error = emitDisjunction(c, term->parentheses.disjunction, currentCountAlreadyChecked, 0, matchDirection);
                    if (!error) atomParenthesesSubpatternEnd(c, term, inputPosition);
                }
                break;
            case Term_ParentheticalAssertion: {
                bool sameDirection = term->matchDirection == matchDirection;
                uint32_t origin = term->matchDirection == Match_Forward && matchDirection == Match_Forward ? term->inputPosition : 0;
                uint32_t available = sameDirection ? inputPosition : term->inputPosition, minimumSize = term->parentheses.disjunction->minimumSize;
                uint32_t alreadyChecked = available < minimumSize ? available : minimumSize;
                ByteTerm *begin = atomParenthesesBegin(c, ByteTerm_ParentheticalAssertionBegin, term->parentheses.subpatternId, (MatchDirection)term->matchDirection, false,
                    sameDirection ? inputPosition - alreadyChecked : inputPosition + alreadyChecked, term->frameLocation, term->frameLocation + YarrStackSpaceForBackTrackInfoParentheticalAssertion);
                begin->invert = term->invert;
                begin->parentMatchDirection = (uint8_t)matchDirection;
                error = emitDisjunction(c, term->parentheses.disjunction, origin + alreadyChecked, alreadyChecked, (MatchDirection)term->matchDirection);
                if (!error) atomParentheticalAssertionEnd(c, term);
                break;
            }
            case Term_DotStarEnclosure: {
                ByteTerm *enclosure = append(c, ByteTerm_DotStarEnclosure, c->pattern->flags, Match_Forward, 0, 0);
                enclosure->anchors.bol = term->anchors.bolAnchor;
                enclosure->anchors.eol = term->anchors.eolAnchor;
                break;
            }
            }
            if (error) return error;
        }
    }
    return YarrError_NoError;
}

typedef struct Block { char *next; } Block;
static void *take(Block *block, const void *from, size_t size)
{
    void *place = block->next;
    if (size) memcpy(place, from, size);
    block->next += (size + 7) & ~(size_t)7;
    return place;
}
#define TAKE(block, v) take((block), (v)->data, (v)->size * sizeof *(v)->data)
#define ROOM(v) (((v)->size * sizeof *(v)->data + 7) & ~(size_t)7)

static bool hasOwnClass(const ByteTerm *term) { return term->type == ByteTerm_CharacterClass || term->type == ByteTerm_CharacterClassBackward; }
static bool isShared(const CharacterClass *characterClass)
{
    for (int i = 0; i < SharedCharacterClass_Count; i++)
        if (characterClass == Yarr_sharedCharacterClass((SharedCharacterClass)i)) return true;
    return false;
}

/// m_userCharacterClasses, without the texts of a class: the tree has made alternatives of them.
static CharacterClass *copyCharacterClass(Block *block, const CharacterClass *from)
{
    CharacterClass *copy = take(block, from, sizeof *from);
    copy->matches8.data = TAKE(block, &from->matches8), copy->matches32.data = TAKE(block, &from->matches32);
    copy->ranges8.data = TAKE(block, &from->ranges8), copy->ranges32.data = TAKE(block, &from->ranges32);
    copy->matches8.capacity = copy->matches8.size, copy->matches32.capacity = copy->matches32.size;
    copy->ranges8.capacity = copy->ranges8.size, copy->ranges32.capacity = copy->ranges32.size;
    memset(&copy->strings, 0, sizeof copy->strings);
    if (from->latin1Table) copy->latin1Table = take(block, from->latin1Table, 256);
    return copy;
}

static BytecodePattern *finish(ByteCompiler *c, VM *vm)
{
    YarrPattern *pattern = c->pattern;
    Vector_append(c->arena, &c->allParenthesesInfo, c->bodyDisjunction);
    HashMap classes = { 0 };
    size_t size = sizeof(BytecodePattern);
    Vector_for(&c->allParenthesesInfo, i) {
        const Disjunction *disjunction = c->allParenthesesInfo.data[i];
        size += sizeof(ByteDisjunction) + ROOM(&disjunction->terms) + ROOM(&disjunction->duplicateNamedGroups);
        Vector_for(&disjunction->terms, k) {
            const ByteTerm *term = &disjunction->terms.data[k];
            const CharacterClass *own = term->atom.characterClass;
            bool isNew = false;
            if (hasOwnClass(term) && !isShared(own)) HashMap_add(c->arena, &classes, (uintptr_t)own, 0, &isNew);
            if (isNew) size += ((sizeof *own + 7) & ~(size_t)7) + ROOM(&own->matches8) + ROOM(&own->matches32) + ROOM(&own->ranges8) + ROOM(&own->ranges32) + (own->latin1Table ? 256 : 0);
        }
    }
    BytecodePattern *out = Yarr_allocateNative(vm, size);
    if (!out) return NULL;
    Block block = { (char *)(out + 1) };
    for (uint32_t i = 0; i < classes.size; i++) classes.entries[i].value = (uintptr_t)copyCharacterClass(&block, (const CharacterClass *)(uintptr_t)classes.entries[i].key);
    Vector_for(&c->allParenthesesInfo, i) {
        Disjunction *disjunction = c->allParenthesesInfo.data[i];
        ByteDisjunction finished = { TAKE(&block, &disjunction->terms), TAKE(&block, &disjunction->duplicateNamedGroups), disjunction->terms.size, disjunction->numSubpatterns, disjunction->frameSize,
            disjunction->duplicateNamedGroups.size };
        disjunction->finished = take(&block, &finished, sizeof finished);
        for (uint32_t k = 0; k < finished.numberOfTerms; k++) {
            ByteTerm *term = &finished.terms[k];
            if (term->type == ByteTerm_ParenthesesSubpattern) term->atom.parenthesesDisjunction = ((Disjunction *)(void *)term->atom.parenthesesDisjunction)->finished;
            uint64_t *copy = hasOwnClass(term) ? HashMap_find(&classes, (uintptr_t)term->atom.characterClass) : NULL;
            if (copy) term->atom.characterClass = (const CharacterClass *)(uintptr_t)*copy;
        }
    }
    if (block.next != (char *)out + size) __builtin_trap();
    uint32_t offsetVectorBase = 2 * (pattern->numSubpatterns + 1);
    *out = (BytecodePattern){ .size = size, .body = c->bodyDisjunction->finished, .flags = pattern->flags, .endAnchoredFixedSize = pattern->endAnchoredFixedSize,
        .newlineCharacterClass = Yarr_sharedCharacterClass(SharedCharacterClass_newline), .wordcharCharacterClass = Yarr_sharedCharacterClass(SharedCharacterClass_wordchar),
        .ignoreCaseWordcharCharacterClass = Yarr_sharedCharacterClass(isEitherUnicode(pattern->flags) ? SharedCharacterClass_wordUnicodeIgnoreCaseChar : SharedCharacterClass_wordchar),
        .offsetVectorBaseForNamedCaptures = offsetVectorBase, .offsetsSize = offsetVectorBase + pattern->numDuplicateNamedCaptureGroups };
    return out;
}

BytecodePattern *Yarr_byteCompileWith(VM *vm, const void *stackLimit, YarrPattern *pattern, YarrErrorCode *error)
{
    ByteCompiler c = { .pattern = pattern, .arena = pattern->arena, .stackLimit = stackLimit };
    c.bodyDisjunction = Arena_allocate(c.arena, sizeof *c.bodyDisjunction);
    c.bodyDisjunction->numSubpatterns = pattern->numSubpatterns;
    c.bodyDisjunction->frameSize = pattern->body->callFrameSize;
    append(&c, ByteTerm_BodyAlternativeBegin, pattern->flags, Match_Forward, 0, 0)->alternative.onceThrough = pattern->body->alternatives.data[0]->onceThrough;
    *error = emitDisjunction(&c, pattern->body, 0, 0, Match_Forward);
    if (*error) return NULL;
    closeAlternative(&c, 0, ByteTerm_BodyAlternativeEnd);
    return finish(&c, vm);
}

typedef struct Move { uintptr_t from, size, delta; } Move;
/// The same address in the new block, once: what has moved already lies outside of the old one.
#define MOVE(m, pointer) ((pointer) = (__typeof__(pointer))((uintptr_t)(pointer) - (m)->from < (m)->size ? (uintptr_t)(pointer) + (m)->delta : (uintptr_t)(pointer)))
static void moveDisjunction(const Move *m, ByteDisjunction *disjunction)
{
    MOVE(m, disjunction->terms);
    MOVE(m, disjunction->duplicateNamedGroups);
    for (uint32_t i = 0; i < disjunction->numberOfTerms; i++) {
        ByteTerm *term = &disjunction->terms[i];
        if (term->type == ByteTerm_ParenthesesSubpattern) {
            MOVE(m, term->atom.parenthesesDisjunction);
            moveDisjunction(m, term->atom.parenthesesDisjunction);
        }
        const CharacterClass *before = term->atom.characterClass;
        if (!hasOwnClass(term) || MOVE(m, term->atom.characterClass) == before) continue;
        CharacterClass *own = (CharacterClass *)(uintptr_t)term->atom.characterClass;
        MOVE(m, own->matches8.data), MOVE(m, own->matches32.data), MOVE(m, own->ranges8.data), MOVE(m, own->ranges32.data), MOVE(m, own->latin1Table);
    }
}

BytecodePattern *BytecodePattern_copyTo(const BytecodePattern *pattern, void *place)
{
    Move m = { (uintptr_t)pattern, pattern->size, (uintptr_t)place - (uintptr_t)pattern };
    BytecodePattern *copy = memcpy(place, pattern, pattern->size);
    MOVE(&m, copy->body);
    moveDisjunction(&m, (ByteDisjunction *)(uintptr_t)copy->body);
    return copy;
}

BytecodePattern *Yarr_byteCompile(VM *vm, YarrPattern *pattern, YarrErrorCode *error) { return Yarr_byteCompileWith(vm, VM_fields(vm)->softStackLimit, pattern, error); }
void BytecodePattern_free(VM *vm, BytecodePattern *pattern) { Yarr_freeNative(vm, pattern); }
uint32_t BytecodePattern_offsetsSize(const BytecodePattern *pattern) { return pattern->offsetsSize; }
size_t BytecodePattern_size(const BytecodePattern *pattern) { return pattern->size; }

static bool searchMatches(const CharacterVector *matches, uint32_t ch)
{
    uint32_t low = 0, high = matches->size;
    while (low < high) {
        uint32_t mid = low + (high - low) / 2;
        if (matches->data[mid] == ch) return true;
        if (matches->data[mid] < ch) low = mid + 1;
        else high = mid;
    }
    return false;
}

static bool searchRanges(const CharacterRangeVector *ranges, uint32_t ch)
{
    uint32_t low = 0, high = ranges->size;
    while (low < high) {
        uint32_t mid = low + (high - low) / 2;
        if (ch < ranges->data[mid].begin) high = mid;
        else if (ch > ranges->data[mid].end) low = mid + 1;
        else return true;
    }
    return false;
}

bool Yarr_testCharacterClass(const CharacterClass *characterClass, uint32_t ch)
{
    if (ch < 0x100) return searchMatches(&characterClass->matches8, ch) || searchRanges(&characterClass->ranges8, ch);
    return searchMatches(&characterClass->matches32, ch) || searchRanges(&characterClass->ranges32, ch);
}

bool YarrInterpreter_poll(YarrInterpreter *self)
{
    if (self->stopped) return false;
    self->stepsUntilPoll = YarrInterpretedStepsBetweenPolls;
    if (self->vm && Yarr_serveStop(self->vm)) {
        self->stopped = JSRegExpResult_ErrorInternal;
        self->stepsUntilPoll = 0;
    }
    return !self->stopped;
}

/// BumpPointerPool::ensureCapacity() and alloc().
void *YarrInterpreter_allocate(YarrInterpreter *self, size_t size)
{
    BumpPointerPool *pool = self->allocatorPool;
    while (size > (size_t)(pool->end - pool->current)) {
        if (!pool->next) {
            if (size > self->remainingCapacity || sizeof(BumpPointerPool) > self->remainingCapacity - size) return NULL;
            size_t poolSize = minimumBumpPoolSize;
            while (poolSize < size + sizeof(BumpPointerPool)) poolSize *= 2;
            BumpPointerPool *next = poolSize > self->remainingCapacity ? NULL : Yarr_allocateNative(self->vm, poolSize);
            if (!next) return NULL;
            self->remainingCapacity -= poolSize;
            *next = (BumpPointerPool){ .current = (char *)(next + 1), .start = (char *)(next + 1), .end = (char *)next + poolSize, .previous = pool,
                .baseMark = pool->baseMark + (uint32_t)(pool->end - pool->start) + 1 };
            ASAN_POISON_MEMORY_REGION(next->start, (size_t)(next->end - next->start));
            pool->next = next;
        }
        pool = pool->next;
    }
    self->allocatorPool = pool;
    void *place = pool->current;
    pool->current += size;
    ASAN_UNPOISON_MEMORY_REGION(place, size);
    return place;
}

/// BumpPointerPool::dealloc(): what was allocated after `position` goes as well.
void YarrInterpreter_free(YarrInterpreter *self, void *position)
{
    BumpPointerPool *pool = self->allocatorPool;
    while ((char *)position < pool->start || (char *)position > pool->end) {
        ASAN_POISON_MEMORY_REGION(pool->start, (size_t)(pool->end - pool->start));
        pool->current = pool->start;
        pool = pool->previous;
        if (!pool) __builtin_trap();
    }
    ASAN_POISON_MEMORY_REGION(position, (size_t)(pool->end - (char *)position));
    pool->current = position;
    self->allocatorPool = pool;
}

void YarrInterpreter_rewind(YarrInterpreter *self, uint32_t mark)
{
    BumpPointerPool *pool = self->allocatorPool;
    while (mark < pool->baseMark) {
        ASAN_POISON_MEMORY_REGION(pool->start, (size_t)(pool->end - pool->start));
        pool->current = pool->start;
        pool = pool->previous;
        if (!pool) __builtin_trap();
    }
    char *position = pool->start + (mark - pool->baseMark);
    if (position > pool->end) __builtin_trap();
    ASAN_POISON_MEMORY_REGION(position, (size_t)(pool->end - position));
    pool->current = position;
    self->allocatorPool = pool;
}

static JSRegExpResult interpret(YarrInterpreter *self, YarrCharSize size, MatchResult *result)
{
    const BytecodePattern *pattern = self->pattern;
    if (!self->output) {
        self->output = YarrInterpreter_allocate(self, ((size_t)pattern->offsetsSize * sizeof(uint32_t) + 7) & ~(size_t)7);
        if (!self->output) return JSRegExpResult_ErrorNoMemory;
    }
    for (uint32_t i = 0; i < pattern->offsetVectorBaseForNamedCaptures; i++) self->output[i] = offsetNoMatch;
    for (uint32_t i = pattern->offsetVectorBaseForNamedCaptures; i < pattern->offsetsSize; i++) self->output[i] = 0;
    if (self->startOffset > self->length) return JSRegExpResult_NoMatch;
    if (pattern->endAnchoredFixedSize != endAnchoredFixedSizeNotSet && self->length >= pattern->endAnchoredFixedSize && self->pos < self->length - pattern->endAnchoredFixedSize)
        self->pos = self->length - pattern->endAnchoredFixedSize;
    DisjunctionContext *context = YarrInterpreter_allocate(self, sizeof *context + pattern->body->frameSize * sizeof(uintptr_t));
    if (!context) return JSRegExpResult_ErrorNoMemory;
    JSRegExpResult answer = size == Char8 ? YarrInterpreter_matchBody8(self, context) : YarrInterpreter_matchBody16(self, context);
    if (self->stopped) return (JSRegExpResult)self->stopped;
    if (answer != JSRegExpResult_Match) return answer;
    self->output[0] = context->matchBegin;
    self->output[1] = context->matchEnd;
    *result = (MatchResult){ context->matchBegin, context->matchEnd };
    return JSRegExpResult_NoMatch;
}

/// `error` is JSRegExpResult_NoMatch when the answer counts, also for a match.
MatchResult Yarr_interpretWith(const MatchingContextHolder *holder, const BytecodePattern *pattern, const void *input, YarrCharSize size, uint32_t length, uint32_t start, int32_t *output, JSRegExpResult *error)
{
    uintptr_t firstPool[128];
    bool isVMThread = holder->matchFrom == MatchFrom_VMThread;
    BumpPointerPool pool = { .current = (char *)firstPool, .start = (char *)firstPool, .end = (char *)firstPool + sizeof firstPool };
    YarrInterpreter self = { .pattern = pattern, .output = (uint32_t *)output, .input = input, .pos = start, .length = length, .startOffset = start, .stepsUntilPoll = YarrInterpretedStepsBetweenPolls,
        .remainingMatchCount = isVMThread ? 0 : YarrMatchLimit, .decodeSurrogatePairs = size == Char16 && isEitherUnicode(pattern->flags), .isEitherUnicodeCompilation = isEitherUnicode(pattern->flags),
        .allocatorPool = &pool, .remainingCapacity = maxRegExpStackSize, .stackLimit = holder->stackLimit, .vm = isVMThread ? holder->vm : NULL };
    MatchResult result = { JSRegExpNoMatch, 0 };
    ASAN_POISON_MEMORY_REGION(firstPool, sizeof firstPool);
    *error = interpret(&self, size, &result);
    ASAN_UNPOISON_MEMORY_REGION(firstPool, sizeof firstPool);
    for (BumpPointerPool *next = pool.next; next;) {
        BumpPointerPool *after = next->next;
        ASAN_UNPOISON_MEMORY_REGION(next->start, (size_t)(next->end - next->start));
        Yarr_freeNative(self.vm, next);
        next = after;
    }
    return result;
}

MatchResult Yarr_interpret(VM *vm, const BytecodePattern *pattern, const void *input, YarrCharSize size, uint32_t length, uint32_t start, int32_t *output, JSRegExpResult *error)
{
    MatchingContextHolder holder = { .vm = vm, .stackLimit = VM_fields(vm)->softStackLimit, .matchFrom = MatchFrom_VMThread };
    return Yarr_interpretWith(&holder, pattern, input, size, length, start, output, error);
}
