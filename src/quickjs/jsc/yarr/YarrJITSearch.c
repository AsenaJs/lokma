/// Yarr's compiler: finding the letter where a match can begin, and the jump by its first letter. After yarr/YarrJIT.cpp (two-clause BSD, Apple Inc. and the V8 project authors), in our own text. Where Bun's
/// fork differs, it counts: which row of places is searched for (findBestCharacterSequence), and when arm64 takes vectors (vectorScanPaysOff).
///
/// 1. BoyerMooreInfo: for the first places of a match, at most 32, the letters that can stand there, by their low seven bits. The best row of places is taken; the letter at its last place is read, and if no
///    place of the row can hold it, the index goes on by the length of the row. A row of one place is searched 16 letters at a time.
/// 2. MaskedAlternativeInfo: two alternatives with four known letters each, compared as words at 16 places at once.
/// 3. The lead of a pair that all alternatives share.
/// 4. BodyAlternativeDispatchInfo: three or more alternatives whose first letters are the same or have nothing in common are entered by a jump on that letter.
///
/// Departure D1 (yarr.h, "A stop that somebody wants"): a search asks after every 2^20 letters. The bound of the loop is the nearer of the end and that distance, so a round costs nothing more; the address
/// of the bitmap is in the scratch register for that, not in regT1.
#include "YarrGenerator.h"
#include "../assembler/MacroAssemblerVector.h"
#include <stdlib.h>
#include <string.h>

enum {
    BoyerMoore_mapSize = 128, BoyerMoore_maxLength = 32, FastCandidates_maxSize = 2, sampleSize = 128, maxCandidateFrequencyForSIMDSearch = 8, maxUnsampledCandidatesForSIMDSearch = 16,
    minimumSampleSizeForFrequency = sampleSize / maxCandidateFrequencyForSIMDSearch, falseCandidateCost = 2, unresolvedCharacterWeight = 4, vectorScanStrideEquivalent = 10,
    MaskedAlternative_patternBytes = 4, MaskedAlternative_maxAlternatives = 2, thresholdForDistinctCharacters = 16, minimumAlternativeCountForDispatch = 3, lettersBetweenStopChecks = 1 << 20,
    vectorLength = 16
};
typedef struct BoyerMooreMap { uint64_t words[2]; } BoyerMooreMap;
typedef struct FastCandidates { uint32_t characters[FastCandidates_maxSize], size; bool isInvalid; } FastCandidates;
typedef struct BoyerMooreBitmap { BoyerMooreMap map; FastCandidates fast; uint32_t count; } BoyerMooreBitmap;
typedef struct BoyerMooreInfo { uint32_t length; BoyerMooreBitmap characters[BoyerMoore_maxLength]; } BoyerMooreInfo;
typedef struct MaskedAlternativeInfo { uint32_t chars[MaskedAlternative_maxAlternatives], masks[MaskedAlternative_maxAlternatives]; } MaskedAlternativeInfo;
typedef struct BodyAlternativeDispatchInfo {
    const CharacterClass *firstCharacterClass;
    uint32_t retryOp;
    JumpList entries, failures;
    Label advanceLabel;
} BodyAlternativeDispatchInfo;
typedef struct SubjectSampler { uint8_t samples[BoyerMoore_mapSize]; uint32_t size; } SubjectSampler;

static bool isASCIIAlpha(uint32_t ch) { return (ch | 32) - 'a' < 26; }
static bool ignoresCase(const PatternTerm *term) { return term->currentFlags & YarrFlag_IgnoreCase; }

static SubjectSampler sampleOf(const G *g)
{
    SubjectSampler s = { 0 };
    uint32_t begin = g->sampleLength > sampleSize ? (g->sampleLength - sampleSize) / 2 : 0;
    if (!g->sample) return s;
    for (uint32_t i = begin; i < g->sampleLength && i < begin + sampleSize; i++, s.size++)
        s.samples[(g->charSize == Char8 ? ((const uint8_t *)g->sample)[i] : ((const uint16_t *)g->sample)[i]) & (BoyerMoore_mapSize - 1)]++;
    return s;
}
static uint32_t frequencyOf(const SubjectSampler *s, uint32_t character) { return s->size ? (uint32_t)s->samples[character] * sampleSize / s->size : 1; }
static bool canResolveCandidateFrequency(const SubjectSampler *s) { return s->size >= minimumSampleSizeForFrequency; }
/// Whether 16 letters at a time are faster for candidates that are so frequent. On x64 always: leaving the vector loop is cheap there.
static bool vectorScanPaysOff(const SubjectSampler *s, uint32_t frequency, uint32_t candidates)
{
    if (YARR_X64) return true;
    return canResolveCandidateFrequency(s) ? frequency <= maxCandidateFrequencyForSIMDSearch : candidates <= maxUnsampledCandidatesForSIMDSearch;
}

static bool mapHas(const BoyerMooreMap *m, uint32_t i) { return m->words[i / 64] >> i % 64 & 1; }
static void mapSet(BoyerMooreMap *m, uint32_t i) { m->words[i / 64] |= UINT64_C(1) << i % 64; }
static void mapMerge(BoyerMooreMap *m, const BoyerMooreMap *other) { m->words[0] |= other->words[0], m->words[1] |= other->words[1]; }
static uint32_t mapCount(const BoyerMooreMap *m) { return (uint32_t)(__builtin_popcountll(m->words[0]) + __builtin_popcountll(m->words[1])); }

static void fastAdd(FastCandidates *f, uint32_t character)
{
    if (f->isInvalid) return;
    for (uint32_t i = 0; i < f->size; i++) if (f->characters[i] == character) return;
    if (f->size < FastCandidates_maxSize) f->characters[f->size++] = character;
    else *f = (FastCandidates){ .isInvalid = true };
}
static void fastMerge(FastCandidates *f, const FastCandidates *other)
{
    if (other->isInvalid) *f = (FastCandidates){ .isInvalid = true };
    for (uint32_t i = 0; i < other->size; i++) fastAdd(f, other->characters[i]);
}

static bool isAllSet(const BoyerMooreBitmap *b) { return b->count == BoyerMoore_mapSize; }
/// Every letter: only the count says so, the map stays as it was.
static void setAll(BoyerMooreBitmap *b) { b->count = BoyerMoore_mapSize; }
static bool bitmapAdd(BoyerMooreBitmap *b, YarrCharSize size, uint32_t character)
{
    if (isAllSet(b)) return false;
    if (size == Char8 && character > 0xff) return true;
    fastAdd(&b->fast, character);
    uint32_t position = character & (BoyerMoore_mapSize - 1);
    if (!mapHas(&b->map, position)) mapSet(&b->map, position), b->count++;
    return !isAllSet(b);
}
static void bitmapAddCharacters(BoyerMooreBitmap *b, YarrCharSize size, const CharacterVector *characters)
{
    Vector_for(characters, i) if (!bitmapAdd(b, size, characters->data[i])) return;
}
static void bitmapAddRanges(BoyerMooreBitmap *b, YarrCharSize size, const CharacterRangeVector *ranges)
{
    Vector_for(ranges, i) {
        uint32_t begin = ranges->data[i].begin, end = ranges->data[i].end;
        if (isAllSet(b)) return;
        if (size == Char8) {
            if (begin > 0xff) return;
            if (end > 0xff) end = 0xff;
        }
        if (end - begin + 1 >= BoyerMoore_mapSize) {
            setAll(b);
            return;
        }
        for (uint32_t c = begin; c <= end; c++) if (!bitmapAdd(b, size, c)) return;
    }
}
static void shortenLength(BoyerMooreInfo *info, uint32_t length) { if (length <= info->length) info->length = length; }

/// Adds what the term can take at `cursor` and behind it. Gives the place behind the term, or notFound if nothing is known from `cursor` on.
static uint32_t collectFromTerm(G *g, const PatternTerm *term, uint32_t cursor, BoyerMooreInfo *info)
{
    const bool isFixed = term->quantityType == Quantifier_FixedCount;
    switch ((PatternTermType)term->type) {
    case Term_AssertionBOL: case Term_AssertionEOL: case Term_AssertionBOI: case Term_AssertionEOI: case Term_AssertionWordBoundary: case Term_ParentheticalAssertion:
    case Term_NumberedForwardReference: case Term_NamedForwardReference: return cursor;
    case Term_NumberedBackReference: case Term_NamedBackReference: case Term_DotStarEnclosure: return notFound;
    case Term_ParenthesesSubpattern: {
        if ((!isFixed && term->quantityType != Quantifier_Greedy) || term->quantityMaxCount != 1 || term->matchDirection != Match_Forward || term->invert) return notFound;
        const PatternDisjunction *disjunction = term->parentheses.disjunction;
        uint32_t minimumCursor = notFound;
        Vector_for(&disjunction->alternatives, i) {
            const PatternAlternative *alternative = disjunction->alternatives.data[i];
            uint32_t alternativeCursor = cursor;
            for (uint32_t t = 0; t < alternative->terms.size && alternativeCursor < info->length; t++) {
                uint32_t next = collectFromTerm(g, &alternative->terms.data[t], alternativeCursor, info);
                if (next == notFound) {
                    shortenLength(info, alternativeCursor);
                    break;
                }
                alternativeCursor = next;
            }
            if (minimumCursor == notFound) minimumCursor = alternativeCursor;
            else if (minimumCursor != alternativeCursor) {
                if (minimumCursor > alternativeCursor) minimumCursor = alternativeCursor;
                shortenLength(info, minimumCursor + 1);
            }
        }
        if (isFixed) return minimumCursor;
        shortenLength(info, cursor + 1);
        return cursor;
    }
    case Term_CharacterClass: case Term_PatternCharacter: {
        if (!isFixed && (term->quantityType != Quantifier_Greedy || term->quantityMaxCount != 1)) return notFound;
        if (term->inputPosition != cursor) return notFound;
        const bool isClass = term->type == Term_CharacterClass;
        const CharacterClass *c = isClass ? term->characterClass : NULL;
        if (g->decodeSurrogatePairs && (isClass ? term->invert || CharacterClass_hasNonBMPCharacters(c) : term->patternCharacter > 0xffff)) return notFound;
        const uint32_t count = isFixed ? term->quantityMaxCount : 1, begin = cursor;
        for (uint32_t i = 0; i < count && cursor < info->length; i++, cursor++) {
            BoyerMooreBitmap *b = &info->characters[cursor];
            if (isClass) {
                if (term->invert || c->anyCharacter) {
                    setAll(b);
                    continue;
                }
                bitmapAddRanges(b, g->charSize, &c->ranges32), bitmapAddCharacters(b, g->charSize, &c->matches32);
                bitmapAddRanges(b, g->charSize, &c->ranges8), bitmapAddCharacters(b, g->charSize, &c->matches8);
            } else if (ignoresCase(term) && isASCIIAlpha(term->patternCharacter)) {
                bitmapAdd(b, g->charSize, term->patternCharacter & ~32u), bitmapAdd(b, g->charSize, term->patternCharacter | 32);
            } else bitmapAdd(b, g->charSize, term->patternCharacter);
        }
        if (isFixed) return cursor;
        shortenLength(info, begin + 1);
        return begin;
    }
    }
    return notFound;
}
static bool collectBoyerMooreInfo(G *g, const PatternDisjunction *disjunction, uint32_t firstAlternative, BoyerMooreInfo *info)
{
    for (uint32_t a = firstAlternative; a < disjunction->alternatives.size; a++) {
        const PatternAlternative *alternative = disjunction->alternatives.data[a];
        uint32_t cursor = 0;
        for (uint32_t t = 0; t < alternative->terms.size && cursor < info->length; t++) {
            uint32_t next = collectFromTerm(g, &alternative->terms.data[t], cursor, info);
            if (next == notFound) {
                shortenLength(info, cursor);
                break;
            }
            cursor = next;
        }
    }
    return info->length;
}

/// The row [begin, end) with the most points. A miss jumps over the whole row, so the points are its length, less for letters that are frequent; one place alone counts ten times if vectors look for it.
static bool findWorthwhileSequence(const BoyerMooreInfo *info, const SubjectSampler *s, bool vectorScanAvailable, uint32_t *beginResult, uint32_t *endResult)
{
    int32_t biggestPoint = INT32_MIN;
    const bool isResolved = canResolveCandidateFrequency(s);
    for (uint32_t begin = 0; begin < info->length; begin++) {
        BoyerMooreMap map = { 0 };
        uint32_t frequency = 0;
        for (uint32_t end = begin + 1; end <= info->length; end++) {
            const BoyerMooreBitmap *candidates = &info->characters[end - 1];
            if (isAllSet(candidates)) break;
            for (uint32_t c = 0; c < BoyerMoore_mapSize; c++)
                if (mapHas(&candidates->map, c) && !mapHas(&map, c)) mapSet(&map, c), frequency += isResolved ? frequencyOf(s, c) : 1;
            const uint32_t count = mapCount(&map);
            if (!count) continue;
            if (frequency > BoyerMoore_mapSize / 2) break;
            int32_t weighted = (int32_t)(isResolved ? frequency : unresolvedCharacterWeight * frequency);
            int32_t point = (int32_t)(end - begin) * BoyerMoore_mapSize * BoyerMoore_mapSize / (BoyerMoore_mapSize + falseCandidateCost * weighted);
            if (vectorScanAvailable && end - begin == 1 && vectorScanPaysOff(s, frequency, count)) point *= vectorScanStrideEquivalent;
            if (point > biggestPoint) biggestPoint = point, *beginResult = begin, *endResult = end;
        }
    }
    return biggestPoint >= 0;
}

/// A letter and the bits that all members of a class have in common.
static bool computeMaskForCharacterClass(const CharacterClass *c, bool ignoreCase, uint8_t *character, uint8_t *mask)
{
    if (!c->matches8.size || c->ranges8.size || c->matches32.size || c->ranges32.size || c->strings.size || c->anyCharacter) return false;
    uint32_t number = 0, first = c->matches8.data[0], differingBits = 0;
    Vector_for(&c->matches8, i) {
        uint32_t ch = c->matches8.data[i];
        bool isPair = ignoreCase && isASCIIAlpha(ch);
        if (ch > 0x7f) return false;
        differingBits |= (first ^ ch) | (isPair ? 0x20 : 0);
        if ((number += isPair ? 2 : 1) > thresholdForDistinctCharacters) return false;
    }
    *mask = (uint8_t)~differingBits, *character = (uint8_t)(first & *mask);
    return true;
}
static bool computeMaskedAlternatives(const PatternDisjunction *disjunction, MaskedAlternativeInfo *info)
{
    if (disjunction->alternatives.size != MaskedAlternative_maxAlternatives) return false;
    for (uint32_t a = 0; a < MaskedAlternative_maxAlternatives; a++) {
        const PatternAlternative *alternative = disjunction->alternatives.data[a];
        if (!alternative->hasFixedSize || alternative->minimumSize < MaskedAlternative_patternBytes || alternative->terms.size < MaskedAlternative_patternBytes) return false;
        for (uint32_t i = 0; i < MaskedAlternative_patternBytes; i++) {
            const PatternTerm *term = &alternative->terms.data[i];
            uint8_t character = 0, mask = 0xff;
            if (term->quantityType != Quantifier_FixedCount || term->quantityMinCount != 1 || term->quantityMaxCount != 1 || term->inputPosition != i) return false;
            if (term->type == Term_PatternCharacter) {
                if (term->patternCharacter > 0x7f) return false;
                character = (uint8_t)term->patternCharacter;
                if (ignoresCase(term) && isASCIIAlpha(character)) mask = 0xdf;
            } else if (term->type != Term_CharacterClass || term->invert || !computeMaskForCharacterClass(term->characterClass, ignoresCase(term), &character, &mask)) return false;
            info->chars[a] |= (uint32_t)(character & mask) << i * 8, info->masks[a] |= (uint32_t)mask << i * 8;
        }
    }
    return true;
}

/// The lead that every letter shares with which the alternative can begin, or 0.
static uint32_t findFirstTermSharedLead(const PatternAlternative *alternative)
{
    if (!alternative->terms.size) return 0;
    const PatternTerm *first = &alternative->terms.data[0];
    if (!first->quantityMinCount) return 0;
    switch ((PatternTermType)first->type) {
    case Term_PatternCharacter: return first->patternCharacter > 0xffff ? 0xd7c0 + (first->patternCharacter >> 10) : 0;
    case Term_CharacterClass: return first->invert ? 0 : Yarr_sharedLeadSurrogate(first->characterClass);
    case Term_ParenthesesSubpattern:
        if (first->matchDirection != Match_Forward || first->invert || first->parentheses.disjunction->alternatives.size != 1) return 0;
        return findFirstTermSharedLead(first->parentheses.disjunction->alternatives.data[0]);
    case Term_AssertionBOL: case Term_AssertionEOL: case Term_AssertionBOI: case Term_AssertionEOI: case Term_AssertionWordBoundary: case Term_NumberedBackReference: case Term_NamedBackReference:
    case Term_NumberedForwardReference: case Term_NamedForwardReference: case Term_ParentheticalAssertion: case Term_DotStarEnclosure: return 0;
    }
    return 0;
}

#define NEW(g, type) ((type *)memset(Arena_allocate((g)->arena, sizeof(type)), 0, sizeof(type)))
void YarrSearch_collect(G *g, PatternDisjunction *disjunction, uint32_t firstAlternative, uint32_t beginOp)
{
    YarrOp *op = &g->ops.data[beginOp];
    if (!disjunction->minimumSize || g->pattern->flags & YarrFlag_Sticky) return;
    BoyerMooreInfo *info = NEW(g, BoyerMooreInfo);
    info->length = disjunction->minimumSize < BoyerMoore_maxLength ? disjunction->minimumSize : BoyerMoore_maxLength;
    if (collectBoyerMooreInfo(g, disjunction, firstAlternative, info)) op->bmInfo = info, g->usesT2 = true;
    MaskedAlternativeInfo masked = { 0 };
    if (g->charSize == Char8 && !(g->pattern->flags & (YarrFlag_Unicode | YarrFlag_UnicodeSets)) && computeMaskedAlternatives(disjunction, &masked)) *(op->maskedAltInfo = NEW(g, MaskedAlternativeInfo)) = masked;
    if (!g->decodeSurrogatePairs) return;
    uint32_t sharedLead = 0;
    for (uint32_t a = firstAlternative; a < disjunction->alternatives.size; a++) {
        uint32_t lead = findFirstTermSharedLead(disjunction->alternatives.data[a]);
        if (!lead || (sharedLead && lead != sharedLead)) return;
        sharedLead = lead;
    }
    op->bodyAltSharedLead = sharedLead;
}

/// regT1 becomes the nearer one of `bound` and 2^20 letters from the index. A bound in regT1 stays there.
static void limitSearch(G *g, GPRReg bound)
{
    add32_irr(J, TrustedImm(lettersBetweenStopChecks), R(index), R(regT0));
    Jump isFar = branch32_crr(J, Below, R(regT0), bound);
    if (bound != R(regT1)) move_rr(J, bound, R(regT0));
    Jump isNear = bound != R(regT1) ? (Jump){ 0 } : MacroAssembler_jump(J);
    Jump_link(J, isFar);
    move_rr(J, R(regT0), R(regT1));
    if (Jump_isSet(isNear)) Jump_link(J, isNear);
}
/// The loop that goes on by `stride` letters. Out of input falls through. `isShort`: only a few letters are left, nobody has to be asked for a stop.
static void generateScalarLoop(G *g, const BoyerMooreMap *map, const FastCandidates *fast, uint32_t stride, uint32_t endIndex, uint32_t checkedOffset, bool isShort, JumpList *matched)
{
    const bool isFast = !fast->isInvalid && fast->size;
    g->searchKind |= (isFast ? YarrSearch_Letters : YarrSearch_Bitmap) | (stride > 1 ? YarrSearch_LongStride : 0);
    Label again = MacroAssembler_label(J);
    if (!isShort) YarrGenerator_emitStopCheck(g), limitSearch(g, R(length));
    if (!isFast) {
        move_ir(J, TrustedImm((int64_t)(uintptr_t)YarrGenerator_boyerMooreBitmap(g, map->words)), scratchRegister);
        MacroAssembler_invalidateAllTempRegisters(J);
    }
    Label loopHead = MacroAssembler_label(J);
    YarrGenerator_readCharacterRaw(g, checkedOffset - endIndex + 1, R(regT0));
    if (isFast) for (uint32_t i = 0; i < fast->size; i++) APPEND(matched, branch32_cri(J, Equal, R(regT0), ScriptImm((int32_t)fast->characters[i])));
    else {
#if YARR_X64
        urshift32_rir(J, R(regT0), TrustedImm(6), R(regT2));
        and32_ir(J, TrustedImm(1), R(regT2));
        load64_xr(J, (BaseIndex){ scratchRegister, R(regT2), TimesEight, 0, Extend_None }, R(regT2));
        APPEND(matched, branchTestBit64_crr(J, NonZero, R(regT2), R(regT0)));
#else
        extractUnsignedBitfield32_riir(J, R(regT0), TrustedImm(6), TrustedImm(1), R(regT2));
        load64_xr(J, (BaseIndex){ scratchRegister, R(regT2), TimesEight, 0, Extend_None }, R(regT2));
        urshift64_rr(J, R(regT0), R(regT2));
        APPEND(matched, branchTest64_cri(J, NonZero, R(regT2), TrustedImm(1)));
#endif
    }
    add32_ir(J, TrustedImm((int32_t)stride), R(index));
    LINK_TO(branch32_crr(J, BelowOrEqual, R(index), isShort ? R(length) : R(regT1)), loopHead);
    if (!isShort) LINK_TO(branch32_crr(J, BelowOrEqual, R(index), R(length)), again);
}

static bool canUseVectorScan(const G *g)
{
    return g->charSize == Char8 && !YarrGenerator_mayCall(g) && g->executionMode != InlineTest && R(vectorTemp0) >= firstFPRIndex && R(vectorTemp0) != InvalidReg && MacroAssembler_supportsVectorSearch();
}
/// What the two vector loops begin with, also after a match that failed: a stop, then regT1 becomes the greatest index for which `needed` letters from index + baseOffset on are there.
static Label beginVectorSearch(G *g, int32_t needed, int32_t baseOffset, JumpList *scalarLoop)
{
    Label entry = MacroAssembler_label(J);
    YarrGenerator_emitStopCheck(g);
    APPEND(scalarLoop, branchSub32_crir(J, Signed, R(length), TrustedImm(needed + baseOffset), R(regT1)));
    APPEND(scalarLoop, branch32_crr(J, Above, R(index), R(regT1)));
    if (baseOffset < 0) APPEND(scalarLoop, branch32_cri(J, Below, R(index), TrustedImm(-baseOffset)));
    limitSearch(g, R(regT1));
    return entry;
}
static V128 repeat32(uint32_t word) { return (V128){ .u32x4 = { word, word, word, word } }; }
static void compareAlternative(G *g, uint32_t mask, FPRReg chars, FPRReg maskRegister, JumpList *found)
{
    const FPRReg input[4] = { R(vectorInput0), R(vectorInput1), R(vectorInput2), R(vectorInput3) }, scratch[4] = { R(vectorScratch0), R(vectorScratch1), R(vectorScratch2), R(vectorScratch3) };
    const bool isMasked = mask != 0xffffffff;
    if (isMasked) for (int i = 0; i < 4; i++) vectorAnd_fff(J, input[i], maskRegister, scratch[i]);
    for (int i = 0; i < 4; i++) vectorEqual32x4_fff(J, isMasked ? scratch[i] : input[i], chars, scratch[i]);
    vectorOr_fff(J, scratch[0], scratch[1], scratch[0]);
    vectorOr_fff(J, scratch[2], scratch[3], scratch[1]);
#if YARR_X64
    vectorOr_fff(J, scratch[0], scratch[1], scratch[0]);
    APPEND(found, branchTest128_cf(J, NonZero, scratch[0]));
#else
    vectorSwizzle2_ffff(J, scratch[0], scratch[1], R(vectorTemp4), scratch[2]);
    moveDoubleTo64_fr(J, scratch[2], R(regT0));
    APPEND(found, branchTest64_cri(J, NonZero, R(regT0), TrustedImm(-1)));
#endif
}
/// Out of input falls through.
static Label generateMultiPatternSearch(G *g, const MaskedAlternativeInfo *info, uint32_t checkedOffset, JumpList *matched)
{
    const int32_t baseOffset = -(int32_t)checkedOffset;
    const uint32_t *chars = info->chars, *masks = info->masks;
    move128ToVector_if(J, repeat32(chars[0]), R(vectorTemp0));
    move128ToVector_if(J, repeat32(masks[0]), R(vectorTemp1));
    if (chars[0] == chars[1]) moveVector_ff(J, R(vectorTemp0), R(vectorTemp2));
    else move128ToVector_if(J, repeat32(chars[1]), R(vectorTemp2));
    if (masks[0] == masks[1]) moveVector_ff(J, R(vectorTemp1), R(vectorTemp3));
    else move128ToVector_if(J, repeat32(masks[1]), R(vectorTemp3));
#if !YARR_X64
    move128ToVector_if(J, (V128){ .u8x16 = { 0, 4, 8, 12, 16, 20, 24, 28 } }, R(vectorTemp4));
#endif
    JumpList scalarLoop = { 0 };
    Label entry = beginVectorSearch(g, vectorLength + 3, baseOffset, &scalarLoop), loopHead = MacroAssembler_label(J);
    add64_rrr(J, R(input), R(index), R(regT0));
    loadVector_mf(J, (Address){ R(regT0), baseOffset }, R(vectorInput0));
    loadVector_mf(J, (Address){ R(regT0), baseOffset + 1 }, R(vectorInput1));
    loadVector_mf(J, (Address){ R(regT0), baseOffset + 2 }, R(vectorInput2));
    loadVector_mf(J, (Address){ R(regT0), baseOffset + 3 }, R(vectorInput3));
    compareAlternative(g, masks[0], R(vectorTemp0), R(vectorTemp1), &scalarLoop);
    compareAlternative(g, masks[1], R(vectorTemp2), R(vectorTemp3), &scalarLoop);
    add32_ir(J, TrustedImm(vectorLength), R(index));
    LINK_TO(branch32_crr(J, BelowOrEqual, R(index), R(regT1)), loopHead);
    LINK_TO(MacroAssembler_jump(J), entry);

    JumpList_link(J, &scalarLoop);
    Label scalarLoopHead = MacroAssembler_label(J);
    Jump failed = branch32_crr(J, Above, R(index), R(length));
    add64_rrr(J, R(input), R(index), R(regT0));
    load32_mr(J, (Address){ R(regT0), baseOffset }, R(regT1));
    for (int i = 0; i < MaskedAlternative_maxAlternatives; i++) {
        if (masks[i] != 0xffffffff) and32_irr(J, TrustedImm((int32_t)masks[i]), R(regT1), R(regT0));
        APPEND(matched, branch32_cri(J, Equal, masks[i] == 0xffffffff ? R(regT1) : R(regT0), ScriptImm((int32_t)chars[i])));
    }
    add32_ir(J, TrustedImm(1), R(index));
    LINK_TO(MacroAssembler_jump(J), scalarLoopHead);
    Jump_link(J, failed);
    return entry;
}
/// One place of the match, 16 letters at a time. The bitmap as a table of 16 bytes: byte by the low four bits of a letter, in it a bit by the next three. Out of input falls through.
static Label generateBitInTableSearch(G *g, const BoyerMooreMap *map, const FastCandidates *fast, uint32_t endIndex, uint32_t checkedOffset, JumpList *matched)
{
    const int32_t baseOffset = -(int32_t)checkedOffset + (int32_t)endIndex - 1;
    const FPRReg table = R(vectorTemp0), lowNibbles = R(vectorTemp1), bitOfHighNibble = R(vectorTemp2), input = R(vectorInput0), s0 = R(vectorScratch0), s1 = R(vectorScratch1), s2 = R(vectorScratch2), s3 = R(vectorScratch3);
    V128 rows = { 0 };
    for (uint32_t c = 0; c < BoyerMoore_mapSize; c++) if (mapHas(map, c)) rows.u8x16[c & 15] |= (uint8_t)(1 << (c >> 4));
    move128ToVector_if(J, rows, table);
    move128ToVector_if(J, repeat32(0x0f0f0f0f), lowNibbles);
    move128ToVector_if(J, (V128){ .u8x16 = { 1, 2, 4, 8, 16, 32, 64, 128, 1, 2, 4, 8, 16, 32, 64, 128 } }, bitOfHighNibble);
    JumpList scalarLoop = { 0 };
    Label entry = beginVectorSearch(g, vectorLength, baseOffset, &scalarLoop), loopHead = MacroAssembler_label(J);
    loadVector_xf(J, (BaseIndex){ R(input), R(index), TimesOne, baseOffset, Extend_None }, input);
    vectorAnd_fff(J, input, lowNibbles, s0);
#if YARR_X64
    vectorUshr16x8_fif(J, input, TrustedImm(4), s1);
#else
    vectorUshrInt8_fif(J, input, TrustedImm(4), s1);
#endif
    vectorAnd_fff(J, s1, lowNibbles, s1);
    vectorSwizzle_fff(J, table, s0, s2);
    vectorSwizzle_fff(J, bitOfHighNibble, s1, s3);
#if YARR_X64
    vectorAnd_fff(J, s2, s3, s0);
    vectorEqual8x16_fff(J, s0, s3, s0);
    vectorBitmask8x16_fr(J, s0, R(regT0));
    Jump isInVector = branchTest32_cri(J, NonZero, R(regT0), TrustedImm(-1));
#else
    vectorTest8x16_fff(J, s2, s3, s0);
    vectorShrnInt8_fif(J, s0, TrustedImm(4), s0);
    moveDoubleTo64_fr(J, s0, R(regT0));
    Jump isInVector = branchTest64_cri(J, NonZero, R(regT0), TrustedImm(-1));
#endif
    add32_ir(J, TrustedImm(vectorLength), R(index));
    LINK_TO(branch32_crr(J, BelowOrEqual, R(index), R(regT1)), loopHead);
    LINK_TO(MacroAssembler_jump(J), entry);

    Jump_link(J, isInVector);
#if YARR_X64
    countTrailingZeros32_rr(J, R(regT0), R(regT0));
#else
    reverseBits64_rr(J, R(regT0), R(regT0));
    countLeadingZeros64_rr(J, R(regT0), R(regT0));
    urshift64_ir(J, TrustedImm(2), R(regT0));
#endif
    add32_rr(J, R(regT0), R(index));
    if (baseOffset < 0) APPEND(&scalarLoop, branch32_crr(J, Above, R(index), R(length)));
    APPEND(matched, MacroAssembler_jump(J));

    JumpList_link(J, &scalarLoop);
    Jump failed = branch32_crr(J, Above, R(index), R(length));
    generateScalarLoop(g, map, fast, 1, endIndex, checkedOffset, true, matched);
    Jump_link(J, failed);
    return entry;
}

/// Behind a search: out of input, then found. The beginning of the match has moved with the index.
static void finishSearch(G *g, YarrOp *op, JumpList *matched)
{
    for (int isFound = 0; isFound < 2; isFound++) {
        if (isFound) JumpList_link(J, matched);
        if (!g->pattern->body->hasFixedSize) YarrGenerator_setMatchStartBefore(g, op->alternative->minimumSize);
        if (!isFound) APPEND(&op->jumps, MacroAssembler_jump(J));
    }
}
bool YarrSearch_emitPrefilters(G *g, YarrOp *op)
{
    JumpList matched = { 0 };
    const bool isEncodable = op->checkedOffset <= INT32_MAX - 64;
    if (op->maskedAltInfo && canUseVectorScan(g) && isEncodable) {
        g->usesSIMD = true, g->searchKind |= YarrSearch_VectorWords;
        op->reentry = generateMultiPatternSearch(g, op->maskedAltInfo, op->checkedOffset, &matched);
        finishSearch(g, op, &matched);
        return false;
    }
    if (op->bmInfo && !op->maskedAltInfo) {
        const SubjectSampler sampler = sampleOf(g);
        const bool hasVectors = canUseVectorScan(g);
        uint32_t begin = 0, end = 0;
        BoyerMooreMap map = { 0 };
        FastCandidates fast = { 0 };
        if (findWorthwhileSequence(op->bmInfo, &sampler, hasVectors, &begin, &end))
            for (uint32_t i = begin; i < end; i++) mapMerge(&map, &op->bmInfo->characters[i].map), fastMerge(&fast, &op->bmInfo->characters[i].fast);
        if (!mapCount(&map)) {
            YarrGenerator_emitStopCheck(g);
            return false;
        }
        uint32_t frequency = 0;
        for (uint32_t c = 0; c < BoyerMoore_mapSize; c++) if (mapHas(&map, c)) frequency += frequencyOf(&sampler, c);
        if (hasVectors && isEncodable && end - begin == 1 && vectorScanPaysOff(&sampler, frequency, mapCount(&map))) {
            g->usesSIMD = true, g->searchKind |= YarrSearch_VectorTable;
            op->reentry = generateBitInTableSearch(g, &map, &fast, end, op->checkedOffset, &matched);
        } else generateScalarLoop(g, &map, &fast, end - begin, end, op->checkedOffset, false, &matched);
        finishSearch(g, op, &matched);
        return false;
    }
    if (op->bodyAltSharedLead && !op->bmInfo) {
        const FastCandidates lead = { .characters = { op->bodyAltSharedLead }, .size = 1 };
        g->searchKind |= YarrSearch_SharedLead;
        generateScalarLoop(g, NULL, &lead, 1, 1, op->checkedOffset, false, &matched);
        finishSearch(g, op, &matched);
        return true;
    }
    YarrGenerator_emitStopCheck(g);
    return false;
}

static int byBegin(const void *a, const void *b) { uint32_t x = ((const CharacterRange *)a)->begin, y = ((const CharacterRange *)b)->begin; return (x > y) - (x < y); }
/// All letters of the class as ranges in order that neither touch nor overlap.
static CharacterRangeVector normalizedRanges(G *g, const CharacterClass *c)
{
    CharacterRangeVector ranges = { 0 }, merged = { 0 };
    Vector_for(&c->matches8, i) Vector_append(g->arena, &ranges, (CharacterRange){ c->matches8.data[i], c->matches8.data[i] });
    Vector_for(&c->ranges8, i) Vector_append(g->arena, &ranges, c->ranges8.data[i]);
    Vector_for(&c->matches32, i) Vector_append(g->arena, &ranges, (CharacterRange){ c->matches32.data[i], c->matches32.data[i] });
    Vector_for(&c->ranges32, i) Vector_append(g->arena, &ranges, c->ranges32.data[i]);
    if (ranges.size) qsort(ranges.data, ranges.size, sizeof(CharacterRange), byBegin);
    Vector_for(&ranges, i) {
        CharacterRange *last = merged.size ? &Vector_last(&merged) : NULL, range = ranges.data[i];
        if (!last || range.begin > last->end + 1) Vector_append(g->arena, &merged, range);
        else if (range.end > last->end) last->end = range.end;
    }
    return merged;
}
static bool rangesEqual(const CharacterRangeVector *a, const CharacterRangeVector *b) { return a->size == b->size && !memcmp(a->data, b->data, a->size * sizeof(CharacterRange)); }
static bool rangesIntersect(const CharacterRangeVector *a, const CharacterRangeVector *b)
{
    for (uint32_t i = 0, j = 0; i < a->size && j < b->size;) {
        if (a->data[i].end < b->data[j].begin) i++;
        else if (b->data[j].end < a->data[i].begin) j++;
        else return true;
    }
    return false;
}
/// The letter or class that the first letter of every match of the alternative has to be, or NULL. Fixed letters from behind may stand in front of it already.
static const PatternTerm *findFirstTerm(const PatternAlternative *alternative)
{
    bool skippedReorderedCharacters = false;
    Vector_for(&alternative->terms, i) {
        const PatternTerm *term = &alternative->terms.data[i];
        if (term->type == Term_PatternCharacter && term->quantityType == Quantifier_FixedCount && term->inputPosition) {
            skippedReorderedCharacters = true;
            continue;
        }
        if (!term->quantityMinCount || term->matchDirection != Match_Forward) return NULL;
        if (term->type == Term_PatternCharacter) return term->inputPosition || ignoresCase(term) ? NULL : term;
        if (term->type == Term_CharacterClass) return term->inputPosition || term->invert || term->characterClass->anyCharacter || term->characterClass->strings.size ? NULL : term;
        if (term->type != Term_ParenthesesSubpattern || skippedReorderedCharacters || term->invert || term->parentheses.disjunction->alternatives.size != 1) return NULL;
        return findFirstTerm(term->parentheses.disjunction->alternatives.data[0]);
    }
    return NULL;
}
static const CharacterClass *classOfFirstTerm(G *g, const PatternTerm *term)
{
    if (term->type == Term_CharacterClass) return term->characterClass;
    CharacterClass *c = NEW(g, CharacterClass);
    Vector_append(g->arena, term->patternCharacter < 256 ? &c->matches8 : &c->matches32, term->patternCharacter);
    c->characterWidths = term->patternCharacter > 0xffff ? CharacterClassWidths_HasNonBMPChars : CharacterClassWidths_HasBMPChars;
    return c;
}
void YarrSearch_setUpDispatch(G *g, PatternDisjunction *disjunction, uint32_t firstAlternative, uint32_t beginOp)
{
    const uint32_t count = disjunction->alternatives.size - firstAlternative;
    if (g->failureReason || count < minimumAlternativeCountForDispatch || g->pattern->flags & (YarrFlag_Sticky | YarrFlag_IgnoreCase) || !disjunction->minimumSize) return;
    Vector(BodyAlternativeDispatchInfo *) infos = { 0 };
    Vector(CharacterRangeVector) classes = { 0 };
    for (uint32_t i = 0; i < count; i++) {
        const PatternAlternative *alternative = disjunction->alternatives.data[firstAlternative + i];
        const PatternTerm *first = alternative->minimumSize == disjunction->alternatives.data[firstAlternative]->minimumSize ? findFirstTerm(alternative) : NULL;
        if (!first) return;
        BodyAlternativeDispatchInfo *info = NEW(g, BodyAlternativeDispatchInfo);
        info->firstCharacterClass = classOfFirstTerm(g, first), info->retryOp = notFound;
        CharacterRangeVector ranges = normalizedRanges(g, info->firstCharacterClass);
        if (!ranges.size) return;
        for (uint32_t j = 0; j < i; j++) if (!rangesEqual(&classes.data[j], &ranges) && rangesIntersect(&classes.data[j], &ranges)) return;
        Vector_append(g->arena, &infos, info);
        Vector_append(g->arena, &classes, ranges);
    }
    Vector(uint32_t) opIndices = { 0 };
    for (uint32_t i = 0, op = beginOp; i < count; i++, op = g->ops.data[op].nextOp) Vector_append(g->arena, &opIndices, op);
    for (uint32_t i = 0; i < count; i++) {
        g->ops.data[opIndices.data[i]].bodyAltDispatchInfo = infos.data[i];
        for (uint32_t j = i + 1; j < count && infos.data[i]->retryOp == notFound; j++) if (rangesEqual(&classes.data[i], &classes.data[j])) infos.data[i]->retryOp = opIndices.data[j];
    }
}
void YarrSearch_emitDispatch(G *g, uint32_t beginOp, bool checkedSharedLead)
{
    const YarrOp *op = &g->ops.data[beginOp];
    const GPRReg character = R(regT0), scratch = R(regT1);
    BodyAlternativeDispatchInfo *beginInfo = op->bodyAltDispatchInfo;
    if (checkedSharedLead) {
        if (op->checkedOffset == 1) APPEND(&beginInfo->failures, branch32_crr(J, Equal, R(index), R(length)));
        YarrGenerator_readCharacterRaw(g, op->checkedOffset - 1, character);
    } else YarrGenerator_readCharacter(g, op->checkedOffset, character);

    Vector(uint32_t) retryOps = { 0 };
    Vector(BodyAlternativeDispatchInfo *) dispatched = { 0 };
    Vector(const CharacterClass *) classes = { 0 };
    Vector(CharacterRangeVector) ranges = { 0 };
    uint32_t lowest = UINT32_MAX, highest = 0;
    for (uint32_t i = beginOp; g->ops.data[i].op != Op_BodyAlternativeEnd; i = g->ops.data[i].nextOp) {
        BodyAlternativeDispatchInfo *info = g->ops.data[i].bodyAltDispatchInfo;
        bool isRetried = false;
        Vector_for(&retryOps, r) isRetried |= retryOps.data[r] == i;
        if (info->retryOp != notFound) Vector_append(g->arena, &retryOps, info->retryOp);
        if (isRetried) continue;
        const CharacterClass *c = info->firstCharacterClass;
        CharacterRangeVector letters = normalizedRanges(g, c);
        if (checkedSharedLead) {
            CharacterClass *trails = NEW(g, CharacterClass);
            Vector_for(&letters, r) {
                letters.data[r] = (CharacterRange){ 0xdc00 | (letters.data[r].begin & 0x3ff), 0xdc00 | (letters.data[r].end & 0x3ff) };
                if (letters.data[r].begin == letters.data[r].end) Vector_append(g->arena, &trails->matches32, letters.data[r].begin);
                else Vector_append(g->arena, &trails->ranges32, letters.data[r]);
            }
            trails->characterWidths = CharacterClassWidths_HasBMPChars;
            c = trails;
        }
        if (letters.data[0].begin < lowest) lowest = letters.data[0].begin;
        if (Vector_last(&letters).end > highest) highest = Vector_last(&letters).end;
        Vector_append(g->arena, &dispatched, info);
        Vector_append(g->arena, &classes, c);
        Vector_append(g->arena, &ranges, letters);
    }
    const bool fitsTable = highest - lowest < 256 && dispatched.size < 255;
    g->searchKind |= fitsTable ? YarrSearch_DispatchTable : YarrSearch_DispatchClasses;
    if (fitsTable) {
        uint8_t table[256] = { 0 };
        Vector_for(&ranges, i) Vector_for(&ranges.data[i], r) for (uint32_t c = ranges.data[i].data[r].begin; c <= ranges.data[i].data[r].end; c++) table[c - lowest] = (uint8_t)(i + 1);
        sub32_ir(J, TrustedImm((int32_t)lowest), character);
        APPEND(&beginInfo->failures, branch32_cri(J, Above, character, TrustedImm((int32_t)(highest - lowest))));
        move_ir(J, TrustedImm((int64_t)(uintptr_t)YarrGenerator_addLatin1Table(g, table)), scratch);
        load8_xr(J, (BaseIndex){ scratch, character, TimesOne, 0, Extend_None }, character);
        Vector_for(&dispatched, i) APPEND(&dispatched.data[i]->entries, branch32_cri(J, Equal, character, TrustedImm((int32_t)i + 1)));
    } else Vector_for(&dispatched, i) YarrGenerator_matchCharacterClass(g, character, scratch, &dispatched.data[i]->entries, classes.data[i]);
    APPEND(&beginInfo->failures, MacroAssembler_jump(J));
    JumpList_link(J, &beginInfo->entries);
}
void YarrSearch_linkEntries(G *g, YarrOp *op) { JumpList_link(J, &op->bodyAltDispatchInfo->entries); }
void YarrSearch_linkAdvance(G *g, YarrOp *beginOp)
{
    BodyAlternativeDispatchInfo *info = beginOp->bodyAltDispatchInfo;
    info->advanceLabel = MacroAssembler_label(J);
    JumpList_linkTo(J, &info->failures, info->advanceLabel);
}
uint32_t YarrSearch_retryOp(const YarrOp *op) { return op->bodyAltDispatchInfo->retryOp; }
Label YarrSearch_advanceLabel(const YarrOp *beginOp) { return beginOp->bodyAltDispatchInfo->advanceLabel; }
