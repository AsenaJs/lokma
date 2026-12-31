/// Yarr's classes of letters: how one is put together, the ten that are always there, those of \p{}, and which letters are the same with `i`. After CharacterClassConstructor of
/// yarr/YarrPattern.cpp, yarr/YarrCanonicalize.h, yarr/YarrUnicodeProperties.cpp and yarr/create_regex_tables (BSD, two clauses).
#include "YarrInternal.h"
#include <stdlib.h>

enum { latin1TableSize = 256, tableSize = 65536 };

static bool isLatin1(uint32_t ch) { return ch <= 0xff; }
static bool isASCII(uint32_t ch) { return ch <= 0x7f; }
static uint32_t min32(uint32_t a, uint32_t b) { return a < b ? a : b; }
static uint32_t max32(uint32_t a, uint32_t b) { return a > b ? a : b; }

#define removeAt(v, index, count) do { memmove((v)->data + (index), (v)->data + (index) + (count), (size_t)((v)->size - (index) - (count)) * sizeof *(v)->data); (v)->size -= (count); } while (0)
#define insertAt(arena, v, index, ...) do { uint32_t insertAt_ = (index); Vector_append((arena), (v), __VA_ARGS__); \
    __typeof__(*(v)->data) inserted_ = Vector_last(v); \
    memmove((v)->data + insertAt_ + 1, (v)->data + insertAt_, (size_t)((v)->size - 1 - insertAt_) * sizeof *(v)->data); (v)->data[insertAt_] = inserted_; } while (0)

/// canonicalRangeInfoFor(). The ranges leave no gap, so it always ends.
static const CanonicalizationRange *canonicalRangeInfoFor(uint32_t ch, const CanonicalizationRange *info, size_t entries)
{
    while (true) {
        size_t candidate = entries >> 1;
        const CanonicalizationRange *candidateInfo = info + candidate;
        if (ch < candidateInfo->begin) entries = candidate;
        else if (ch <= candidateInfo->end) return candidateInfo;
        else {
            info = candidateInfo + 1;
            entries -= candidate + 1;
        }
    }
}
const CanonicalizationRange *Yarr_ucs2CanonicalRangeInfoFor(uint32_t ch) { return canonicalRangeInfoFor(ch, ucs2RangeInfo, ucs2CanonicalizationRanges); }
const CanonicalizationRange *Yarr_unicodeCanonicalRangeInfoFor(uint32_t ch) { return canonicalRangeInfoFor(ch, unicodeRangeInfo, unicodeCanonicalizationRanges); }

uint32_t Yarr_getCanonicalPair(const CanonicalizationRange *info, uint32_t ch)
{
    switch (info->type) {
    case CanonicalizeRangeLo: return ch + info->value;
    case CanonicalizeRangeHi: return ch - info->value;
    case CanonicalizeAlternatingAligned: return ch ^ 1;
    case CanonicalizeAlternatingUnaligned: return ((ch - 1) ^ 1) + 1;
    case CanonicalizeUnique:
    case CanonicalizeSet: break;
    }
    abort();
}

static bool areCanonicallyEquivalent(uint32_t a, uint32_t b, const CanonicalizationRange *info, const uint32_t *const *characterSetInfo)
{
    switch (info->type) {
    case CanonicalizeUnique: return a == b;
    case CanonicalizeSet:
        for (const uint32_t *set = characterSetInfo[info->value]; *set; set++) if (*set == b) return true;
        return false;
    case CanonicalizeRangeLo: return a == b || a + info->value == b;
    case CanonicalizeRangeHi: return a == b || a - info->value == b;
    case CanonicalizeAlternatingAligned: return (a | 1) == (b | 1);
    case CanonicalizeAlternatingUnaligned: return ((a - 1) | 1) == ((b - 1) | 1);
    }
    abort();
}
bool Yarr_areUCS2CanonicallyEquivalent(uint16_t a, uint16_t b) { return areCanonicallyEquivalent(a, b, Yarr_ucs2CanonicalRangeInfoFor(a), ucs2CharacterSetInfo); }
bool Yarr_areUnicodeCanonicallyEquivalent(uint32_t a, uint32_t b) { return areCanonicallyEquivalent(a, b, Yarr_unicodeCanonicalRangeInfoFor(a), unicodeCharacterSetInfo); }

void CharacterClassConstructor_init(CharacterClassConstructor *c, Arena *arena, bool isCaseInsensitive, YarrCompileMode mode)
{
    *c = (CharacterClassConstructor){ .arena = arena, .isCaseInsensitive = isCaseInsensitive, .compileMode = (uint8_t)mode };
}

void CharacterClassConstructor_reset(CharacterClassConstructor *c) { CharacterClassConstructor_init(c, c->arena, c->isCaseInsensitive, c->compileMode); }

static bool isUnionSetOp(const CharacterClassConstructor *c) { return c->setOp == SetOp_Default || c->setOp == SetOp_Union; }

/// compareUTF32Strings(): longer ones first, those of one length by their letters.
static int compareUTF32Strings(const void *left, const void *right)
{
    const struct YarrText *a = left, *b = right;
    if (a->length != b->length) return a->length > b->length ? -1 : 1;
    for (uint32_t i = 0; i < a->length; i++) if (a->letters[i] != b->letters[i]) return a->letters[i] < b->letters[i] ? -1 : 1;
    return 0;
}
static int compareCharacters(const void *left, const void *right)
{
    uint32_t a = *(const uint32_t *)left, b = *(const uint32_t *)right;
    return a < b ? -1 : a > b;
}
static void sortStrings(YarrTextVector *strings) { if (strings->size > 1) qsort(strings->data, strings->size, sizeof *strings->data, compareUTF32Strings); }

static void mergeRangesFrom(CharacterRangeVector *ranges, uint32_t index)
{
    uint32_t next = index + 1, end = next;
    while (end < ranges->size && ranges->data[end].begin <= ranges->data[index].end + 1) {
        ranges->data[index].end = max32(ranges->data[index].end, ranges->data[end].end);
        end++;
    }
    if (end > next) removeAt(ranges, next, end - next);
}

static void addSortedRangeTo(CharacterClassConstructor *c, CharacterRangeVector *ranges, uint32_t lo, uint32_t hi)
{
    uint32_t index = 0, count = ranges->size;
    while (count) {
        uint32_t half = count >> 1;
        if ((uint64_t)ranges->data[index + half].end + 1 < lo) {
            index += half + 1;
            count -= half + 1;
        } else count = half;
    }
    if (index == ranges->size) {
        Vector_append(c->arena, ranges, (CharacterRange){ lo, hi });
        return;
    }
    CharacterRange *range = &ranges->data[index];
    if (hi < range->begin) {
        if (hi == range->begin - 1) range->begin = lo;
        else insertAt(c->arena, ranges, index, (CharacterRange){ lo, hi });
        return;
    }
    range->begin = min32(range->begin, lo);
    range->end = max32(range->end, hi);
    mergeRangesFrom(ranges, index);
}

/// addSorted(matches, ch): two neighbours become a range.
static void addSortedTo(CharacterClassConstructor *c, CharacterVector *matches, uint32_t ch)
{
    uint32_t pos = 0, range = matches->size;
    CharacterRangeVector *ranges = isLatin1(ch) ? &c->ranges8 : &c->ranges32;
    while (range) {
        uint32_t index = range >> 1;
        int32_t val = (int32_t)(matches->data[pos + index] - ch);
        if (!val) return;
        if (val > 0) {
            if (val == 1) {
                uint32_t lo = ch;
                removeAt(matches, pos + index, 1);
                if (pos + index > 0 && matches->data[pos + index - 1] == ch - 1) {
                    lo = ch - 1;
                    removeAt(matches, pos + index - 1, 1);
                }
                addSortedRangeTo(c, ranges, lo, ch + 1);
                return;
            }
            range = index;
        } else {
            if (val == -1) {
                uint32_t hi = ch;
                removeAt(matches, pos + index, 1);
                if (pos + index + 1 < matches->size && matches->data[pos + index + 1] == ch + 1) {
                    hi = ch + 1;
                    removeAt(matches, pos + index + 1, 1);
                }
                addSortedRangeTo(c, ranges, ch - 1, hi);
                return;
            }
            pos += index + 1;
            range -= index + 1;
        }
    }
    insertAt(c->arena, matches, pos, ch);
}

static void addSorted(CharacterClassConstructor *c, uint32_t ch) { addSortedTo(c, isLatin1(ch) ? &c->matches8 : &c->matches32, ch); }

static void addSortedRange(CharacterClassConstructor *c, uint32_t lo, uint32_t hi)
{
    if (lo == hi) {
        addSorted(c, lo);
        return;
    }
    if (isLatin1(lo)) {
        uint32_t latin1Hi = min32(hi, 0xff);
        if (lo == latin1Hi) addSortedTo(c, &c->matches8, lo);
        else addSortedRangeTo(c, &c->ranges8, lo, latin1Hi);
        if (isLatin1(hi)) return;
        lo = 0x100;
        if (lo == hi) {
            addSortedTo(c, &c->matches32, hi);
            return;
        }
    }
    addSortedRangeTo(c, &c->ranges32, lo, hi);
}

static void addCanonicalizedRange(CharacterClassConstructor *c, uint32_t lo, uint32_t hi, const CanonicalizationRange *info, const uint32_t *const *characterSetInfo)
{
    while (true) {
        uint32_t end = min32(info->end, hi);
        switch (info->type) {
        case CanonicalizeUnique: break;
        case CanonicalizeSet:
            for (const uint32_t *set = characterSetInfo[info->value]; *set; set++) addSorted(c, *set);
            break;
        case CanonicalizeRangeLo: addSortedRange(c, lo + info->value, end + info->value); break;
        case CanonicalizeRangeHi: addSortedRange(c, lo - info->value, end - info->value); break;
        case CanonicalizeAlternatingAligned:
            if (lo & 1) addSortedRange(c, lo - 1, lo - 1);
            if (!(end & 1)) addSortedRange(c, end + 1, end + 1);
            break;
        case CanonicalizeAlternatingUnaligned:
            if (!(lo & 1)) addSortedRange(c, lo - 1, lo - 1);
            if (end & 1) addSortedRange(c, end + 1, end + 1);
            break;
        }
        if (hi == end) return;
        info++;
        lo = info->begin;
    }
}

static void unionStrings(CharacterClassConstructor *c, const YarrTextVector *rhs)
{
    YarrTextVector result = { 0 };
    uint32_t l = 0, r = 0;
    while (l < c->strings.size && r < rhs->size) {
        int compared = compareUTF32Strings(&c->strings.data[l], &rhs->data[r]);
        if (compared <= 0) {
            Vector_append(c->arena, &result, c->strings.data[l]);
            l++;
            if (!compared) r++;
        } else {
            Vector_append(c->arena, &result, rhs->data[r]);
            r++;
        }
    }
    for (; l < c->strings.size; l++) Vector_append(c->arena, &result, c->strings.data[l]);
    for (; r < rhs->size; r++) Vector_append(c->arena, &result, rhs->data[r]);
    c->strings = result;
    c->mayContainStrings = result.size;
}

static void intersectionStrings(CharacterClassConstructor *c, const YarrTextVector *rhs)
{
    uint32_t kept = 0, r = 0;
    for (uint32_t l = 0; l < c->strings.size && r < rhs->size;) {
        int compared = compareUTF32Strings(&c->strings.data[l], &rhs->data[r]);
        if (!compared) {
            c->strings.data[kept++] = c->strings.data[l++];
            r++;
        } else if (compared < 0) l++;
        else r++;
    }
    c->strings.size = kept;
    c->mayContainStrings = kept;
}

static void subtractionStrings(CharacterClassConstructor *c, const YarrTextVector *rhs)
{
    uint32_t kept = 0, l = 0, r = 0;
    while (l < c->strings.size && r < rhs->size) {
        int compared = compareUTF32Strings(&c->strings.data[l], &rhs->data[r]);
        if (!compared) {
            l++;
            r++;
        } else if (compared < 0) c->strings.data[kept++] = c->strings.data[l++];
        else r++;
    }
    while (l < c->strings.size) c->strings.data[kept++] = c->strings.data[l++];
    c->strings.size = kept;
    c->mayContainStrings = kept;
}

static void performSetOpWithStrings(CharacterClassConstructor *c, const YarrTextVector *strings)
{
    if (c->compileMode != CompileMode_UnicodeSets) return;
    switch ((CharacterClassSetOp)c->setOp) {
    case SetOp_Default:
    case SetOp_Union: unionStrings(c, strings); break;
    case SetOp_Intersection: intersectionStrings(c, strings); break;
    case SetOp_Subtraction: subtractionStrings(c, strings); break;
    }
}

static void setBits(uint64_t *bits, uint32_t lo, uint32_t hi)
{
    for (uint32_t i = lo >> 6; i <= hi >> 6; i++) {
        uint64_t word = ~(uint64_t)0;
        if (i == lo >> 6) word &= ~(uint64_t)0 << (lo & 63);
        if (i == hi >> 6) word &= ~(uint64_t)0 >> (63 - (hi & 63));
        bits[i] |= word;
    }
}

static void combineBits(uint64_t *lhs, const uint64_t *rhs, uint32_t words, CharacterClassSetOp setOp)
{
    for (uint32_t i = 0; i < words; i++) {
        switch (setOp) {
        case SetOp_Default:
        case SetOp_Union: lhs[i] |= rhs[i]; break;
        case SetOp_Intersection: lhs[i] &= rhs[i]; break;
        case SetOp_Subtraction: lhs[i] &= ~rhs[i]; break;
        }
    }
}

static void setLatin1(CharacterClassConstructor *c, const uint64_t *bits)
{
    c->matches8 = (CharacterVector){ 0 };
    c->ranges8 = (CharacterRangeVector){ 0 };
    for (uint32_t i = 0; i < latin1TableSize;) {
        uint64_t word = bits[i >> 6] >> (i & 63);
        if (!word) {
            i = (i | 63) + 1;
            continue;
        }
        uint32_t begin = i + (uint32_t)__builtin_ctzll(word), end = begin;
        while (end + 1 < latin1TableSize && bits[(end + 1) >> 6] >> ((end + 1) & 63) & 1) end++;
        if (begin == end) Vector_append(c->arena, &c->matches8, begin);
        else Vector_append(c->arena, &c->ranges8, (CharacterRange){ begin, end });
        i = end + 1;
    }
}

static void latin1Bits(uint64_t *bits, const CharacterVector *matches, const CharacterRangeVector *ranges)
{
    Vector_for(matches, i) setBits(bits, matches->data[i], matches->data[i]);
    Vector_for(ranges, i) setBits(bits, ranges->data[i].begin, ranges->data[i].end);
}

static void latin1Op(CharacterClassConstructor *c, const CharacterVector *matches, const CharacterRangeVector *ranges)
{
    uint64_t lhs[4] = { 0 }, rhs[4] = { 0 };
    latin1Bits(lhs, &c->matches8, &c->ranges8);
    latin1Bits(rhs, matches, ranges);
    combineBits(lhs, rhs, 4, c->setOp);
    setLatin1(c, lhs);
}

static void latin1Invert(CharacterClassConstructor *c)
{
    uint64_t bits[4] = { 0 };
    latin1Bits(bits, &c->matches8, &c->ranges8);
    for (uint32_t i = 0; i < 4; i++) bits[i] = ~bits[i];
    setLatin1(c, bits);
}

/// Letters and ranges, each list sorted, as one list of ranges with gaps between them.
static CharacterRangeVector joinedRanges(Arena *arena, const CharacterVector *matches, const CharacterRangeVector *ranges)
{
    CharacterRangeVector result = { 0 };
    for (uint32_t m = 0, r = 0; m < matches->size || r < ranges->size;) {
        CharacterRange next;
        if (r == ranges->size || (m < matches->size && matches->data[m] < ranges->data[r].begin)) {
            next = (CharacterRange){ matches->data[m], matches->data[m] };
            m++;
        } else next = ranges->data[r++];
        if (result.size && next.begin <= Vector_last(&result).end + 1) Vector_last(&result).end = max32(Vector_last(&result).end, next.end);
        else Vector_append(arena, &result, next);
    }
    return result;
}

/// The place where range number `i / 2` begins (even) or where the letters behind it begin (odd).
static uint32_t edge(const CharacterRangeVector *ranges, uint32_t i)
{
    if (i >= ranges->size * 2) return UINT32_MAX;
    return i & 1 ? ranges->data[i / 2].end + 1 : ranges->data[i / 2].begin;
}

/// nonLatin1OpSorted(). JavaScriptCore marks each letter in bits, 2,048 at a time, so that every class inside of another costs a walk over all of Unicode; this goes from edge to edge and gives
/// the same letters in the same lists.
static void nonLatin1OpSorted(CharacterClassConstructor *c, const CharacterVector *rhsMatches, const CharacterRangeVector *rhsRanges)
{
    CharacterRangeVector lhs = joinedRanges(c->arena, &c->matches32, &c->ranges32), rhs = joinedRanges(c->arena, rhsMatches, rhsRanges);
    c->matches32 = (CharacterVector){ 0 };
    c->ranges32 = (CharacterRangeVector){ 0 };
    uint32_t l = 0, r = 0, begin = 0;
    bool inside = false;
    while (l < lhs.size * 2 || r < rhs.size * 2) {
        uint32_t here = min32(edge(&lhs, l), edge(&rhs, r));
        l += edge(&lhs, l) == here;
        r += edge(&rhs, r) == here;
        bool isInside = false;
        switch ((CharacterClassSetOp)c->setOp) {
        case SetOp_Default:
        case SetOp_Union: isInside = l & 1 || r & 1; break;
        case SetOp_Intersection: isInside = l & 1 && r & 1; break;
        case SetOp_Subtraction: isInside = l & 1 && !(r & 1); break;
        }
        if (isInside == inside) continue;
        inside = isInside;
        if (inside) begin = here;
        else if (begin == here - 1) Vector_append(c->arena, &c->matches32, begin);
        else Vector_append(c->arena, &c->ranges32, (CharacterRange){ begin, here - 1 });
    }
}

static void nonLatin1Invert(CharacterClassConstructor *c)
{
    uint8_t currentSetOp = c->setOp;
    CharacterVector matches = c->matches32;
    CharacterRangeVector ranges = c->ranges32;
    c->setOp = SetOp_Subtraction;
    c->matches32 = (CharacterVector){ 0 };
    c->ranges32 = (CharacterRangeVector){ 0 };
    Vector_append(c->arena, &c->ranges32, (CharacterRange){ 0x100, UCHAR_MAX_VALUE });
    nonLatin1OpSorted(c, &matches, &ranges);
    c->setOp = currentSetOp;
}

static void performSetOpWithMatches(CharacterClassConstructor *c, const CharacterVector *matches8, const CharacterRangeVector *ranges8, const CharacterVector *matches32,
    const CharacterRangeVector *ranges32)
{
    if (c->compileMode != CompileMode_UnicodeSets) return;
    latin1Op(c, matches8, ranges8);
    CharacterVector sorted = { 0 };
    Vector_for(matches32, i) Vector_append(c->arena, &sorted, matches32->data[i]);
    if (sorted.size > 1) qsort(sorted.data, sorted.size, sizeof *sorted.data, compareCharacters);
    nonLatin1OpSorted(c, &sorted, ranges32);
}

void CharacterClassConstructor_performSetOpWith(CharacterClassConstructor *c, const CharacterClassConstructor *rhs)
{
    performSetOpWithStrings(c, &rhs->strings);
    performSetOpWithMatches(c, &rhs->matches8, &rhs->ranges8, &rhs->matches32, &rhs->ranges32);
}

void CharacterClassConstructor_append(CharacterClassConstructor *c, const CharacterClass *other)
{
    if (c->setOp != SetOp_Default) {
        performSetOpWithStrings(c, &other->strings);
        performSetOpWithMatches(c, &other->matches8, &other->ranges8, &other->matches32, &other->ranges32);
        return;
    }
    Vector_for(&other->strings, i) Vector_append(c->arena, &c->strings, other->strings.data[i]);
    Vector_for(&other->matches8, i) addSortedTo(c, &c->matches8, other->matches8.data[i]);
    Vector_for(&other->ranges8, i) addSortedRangeTo(c, &c->ranges8, other->ranges8.data[i].begin, other->ranges8.data[i].end);
    Vector_for(&other->matches32, i) addSortedTo(c, &c->matches32, other->matches32.data[i]);
    Vector_for(&other->ranges32, i) addSortedRangeTo(c, &c->ranges32, other->ranges32.data[i].begin, other->ranges32.data[i].end);
    c->mayContainStrings |= other->strings.size != 0;
}

/// What lies between the letters of `matches` and `ranges` from `min` to `max`.
static void addInverted(CharacterClassConstructor *c, uint32_t min, uint32_t max, const CharacterVector *matches, const CharacterRangeVector *ranges)
{
    uint32_t lo = min, m = 0, r = 0;
    while (m < matches->size || r < ranges->size) {
        CharacterRange next;
        if (m < matches->size && (r == ranges->size || matches->data[m] < ranges->data[r].begin)) {
            next = (CharacterRange){ matches->data[m], matches->data[m] };
            m++;
        } else next = ranges->data[r++];
        if (lo < next.begin) addSortedRange(c, lo, next.begin - 1);
        lo = next.end + 1;
    }
    if (lo < max + 1) addSortedRange(c, lo, max);
}

void CharacterClassConstructor_appendInverted(CharacterClassConstructor *c, const CharacterClass *other)
{
    if (other->strings.size) {
        c->mayContainStrings = true;
        c->invertedStrings = true;
    }
    if (isUnionSetOp(c)) {
        addInverted(c, 0, 0xff, &other->matches8, &other->ranges8);
        addInverted(c, 0x100, UCHAR_MAX_VALUE, &other->matches32, &other->ranges32);
        return;
    }
    CharacterClassConstructor inverted;
    CharacterClassConstructor_init(&inverted, c->arena, false, c->compileMode);
    addInverted(&inverted, 0, 0xff, &other->matches8, &other->ranges8);
    addInverted(&inverted, 0x100, UCHAR_MAX_VALUE, &other->matches32, &other->ranges32);
    CharacterClassConstructor_performSetOpWith(c, &inverted);
}

/// All letters that are the same as `ch` with u or v and `i`, into the list where each belongs.
static void appendUnicodeEquivalents(CharacterClassConstructor *c, uint32_t ch, CharacterVector *matches8, CharacterVector *matches32)
{
    uint32_t pair[3] = { ch, 0, 0 };
    const uint32_t *set = pair;
    if (c->isCaseInsensitive) {
        const CanonicalizationRange *info = Yarr_unicodeCanonicalRangeInfoFor(ch);
        if (info->type == CanonicalizeSet) set = unicodeCharacterSetInfo[info->value];
        else if (info->type != CanonicalizeUnique) pair[1] = Yarr_getCanonicalPair(info, ch);
    }
    if (!ch) Vector_append(c->arena, matches8, 0);
    for (; *set; set++) Vector_append(c->arena, isLatin1(*set) ? matches8 : matches32, *set);
}

static void putCharNonUnion(CharacterClassConstructor *c, uint32_t ch)
{
    CharacterVector matches8 = { 0 }, matches32 = { 0 };
    CharacterRangeVector noRanges = { 0 };
    if (c->setOp == SetOp_Intersection) c->strings.size = 0;
    appendUnicodeEquivalents(c, ch, &matches8, &matches32);
    performSetOpWithMatches(c, &matches8, &noRanges, &matches32, &noRanges);
}

void CharacterClassConstructor_putUCS2IgnoreCase(CharacterClassConstructor *c, uint32_t ch, const CanonicalizationRange *info)
{
    if (info->type == CanonicalizeSet) {
        for (const uint32_t *set = ucs2CharacterSetInfo[info->value]; *set; set++) addSorted(c, *set);
        return;
    }
    addSorted(c, ch);
    addSorted(c, Yarr_getCanonicalPair(info, ch));
}

void CharacterClassConstructor_putUnicodeIgnoreCase(CharacterClassConstructor *c, uint32_t ch, const CanonicalizationRange *info)
{
    if (info->type == CanonicalizeSet) {
        for (const uint32_t *set = unicodeCharacterSetInfo[info->value]; *set; set++) addSorted(c, *set);
        return;
    }
    addSorted(c, ch);
    addSorted(c, Yarr_getCanonicalPair(info, ch));
}

void CharacterClassConstructor_putChar(CharacterClassConstructor *c, uint32_t ch)
{
    if (!isUnionSetOp(c)) {
        putCharNonUnion(c, ch);
        return;
    }
    if (!c->isCaseInsensitive) {
        addSorted(c, ch);
        return;
    }
    if (c->compileMode == CompileMode_Legacy) {
        if (isASCII(ch)) {
            bool isAlpha = (ch | 0x20) >= 'a' && (ch | 0x20) <= 'z';
            if (isAlpha) addSortedTo(c, &c->matches8, ch & ~0x20u);
            addSortedTo(c, &c->matches8, isAlpha ? ch | 0x20 : ch);
            return;
        }
        const CanonicalizationRange *info = Yarr_ucs2CanonicalRangeInfoFor(ch);
        if (info->type == CanonicalizeUnique) addSorted(c, ch);
        else CharacterClassConstructor_putUCS2IgnoreCase(c, ch, info);
        return;
    }
    const CanonicalizationRange *info = Yarr_unicodeCanonicalRangeInfoFor(ch);
    if (info->type == CanonicalizeUnique) addSorted(c, ch);
    else CharacterClassConstructor_putUnicodeIgnoreCase(c, ch, info);
}

static void putUCS2Range(CharacterClassConstructor *c, uint32_t lo, uint32_t hi)
{
    if (isASCII(lo)) {
        uint32_t asciiHi = min32(hi, 0x7f);
        addSortedRange(c, lo, asciiHi);
        if (c->isCaseInsensitive) {
            if (lo <= 'Z' && asciiHi >= 'A') addSortedRange(c, max32(lo, 'A') + ('a' - 'A'), min32(asciiHi, 'Z') + ('a' - 'A'));
            if (lo <= 'z' && asciiHi >= 'a') addSortedRange(c, max32(lo, 'a') - ('a' - 'A'), min32(asciiHi, 'z') - ('a' - 'A'));
        }
    }
    if (isASCII(hi)) return;
    lo = max32(lo, 0x80);
    addSortedRange(c, lo, hi);
    if (c->isCaseInsensitive) addCanonicalizedRange(c, lo, hi, Yarr_ucs2CanonicalRangeInfoFor(lo), ucs2CharacterSetInfo);
}

static void putUnicodeRange(CharacterClassConstructor *c, uint32_t lo, uint32_t hi)
{
    addSortedRange(c, lo, hi);
    if (c->isCaseInsensitive) addCanonicalizedRange(c, lo, hi, Yarr_unicodeCanonicalRangeInfoFor(lo), unicodeCharacterSetInfo);
}

void CharacterClassConstructor_putRange(CharacterClassConstructor *c, uint32_t lo, uint32_t hi)
{
    if (c->compileMode == CompileMode_Legacy) putUCS2Range(c, lo, hi);
    else putUnicodeRange(c, lo, hi);
}

void CharacterClassConstructor_putUnicodeIgnoreCaseClass(CharacterClassConstructor *c, const CharacterClass *other)
{
    Vector_for(&other->strings, i) Vector_append(c->arena, &c->strings, other->strings.data[i]);
    Vector_for(&other->matches8, i) CharacterClassConstructor_putChar(c, other->matches8.data[i]);
    Vector_for(&other->ranges8, i) putUnicodeRange(c, other->ranges8.data[i].begin, other->ranges8.data[i].end);
    Vector_for(&other->matches32, i) CharacterClassConstructor_putChar(c, other->matches32.data[i]);
    Vector_for(&other->ranges32, i) putUnicodeRange(c, other->ranges32.data[i].begin, other->ranges32.data[i].end);
    c->mayContainStrings |= other->strings.size != 0;
}

void CharacterClassConstructor_atomClassStringDisjunction(CharacterClassConstructor *c, YarrTextVector *strings)
{
    YarrTextVector longer = { 0 };
    CharacterVector matches8 = { 0 }, matches32 = { 0 };
    CharacterRangeVector noRanges = { 0 };
    sortStrings(strings);
    Vector_for(strings, i) {
        if (strings->data[i].length == 1) appendUnicodeEquivalents(c, strings->data[i].letters[0], &matches8, &matches32);
        else Vector_append(c->arena, &longer, strings->data[i]);
    }
    performSetOpWithStrings(c, &longer);
    performSetOpWithMatches(c, &matches8, &noRanges, &matches32, &noRanges);
}

void CharacterClassConstructor_invertMatches(CharacterClassConstructor *c)
{
    if (c->strings.size) c->invertedStrings = true;
    latin1Invert(c);
    nonLatin1Invert(c);
}

static void coalesceMatchesAndRanges(CharacterVector *matches, CharacterRangeVector *ranges)
{
    uint32_t m = 0, r = 0;
    while (m < matches->size && r < ranges->size) {
        CharacterRange *range = &ranges->data[r];
        if (range->begin) {
            while (m < matches->size && matches->data[m] < range->begin - 1) m++;
            if (m < matches->size && matches->data[m] == range->begin - 1) {
                range->begin = matches->data[m];
                removeAt(matches, m, 1);
            }
        }
        uint32_t end = m;
        while (end < matches->size && matches->data[end] < range->end + 1) end++;
        if (m != end) removeAt(matches, m, end - m);
        if (m < matches->size) {
            if (matches->data[m] > range->end + 1) {
                r++;
                continue;
            }
            range->end = matches->data[m];
            removeAt(matches, m, 1);
            mergeRangesFrom(ranges, r);
        }
    }
    for (uint32_t i = ranges->size; i-- > 1;) {
        if (ranges->data[i].begin == ranges->data[i - 1].end + 1) {
            ranges->data[i - 1].end = ranges->data[i].end;
            removeAt(ranges, i, 1);
        }
    }
}

static uint8_t characterWidths(const CharacterClass *c)
{
    uint8_t widths = CharacterClassWidths_Unknown;
    if (c->matches8.size || c->ranges8.size) widths |= CharacterClassWidths_HasBMPChars;
    if (c->matches32.size) {
        if (c->matches32.data[0] <= 0xffff) widths |= CharacterClassWidths_HasBMPChars;
        if (Vector_last(&c->matches32) > 0xffff) widths |= CharacterClassWidths_HasNonBMPChars;
    }
    if (c->ranges32.size) {
        if (c->ranges32.data[0].begin <= 0xffff) widths |= CharacterClassWidths_HasBMPChars;
        if (Vector_last(&c->ranges32).end > 0xffff) widths |= CharacterClassWidths_HasNonBMPChars;
    }
    return widths;
}

/// buildLatin1TableIfBeneficial(): from two entries on that lie 64 letters apart.
static void buildLatin1TableIfBeneficial(Arena *arena, CharacterClass *c)
{
    if (c->strings.size || c->anyCharacter || c->table) return;
    if (c->matches8.size + c->ranges8.size < 2) return;
    uint32_t low = c->ranges8.size ? c->ranges8.data[0].begin : c->matches8.data[0];
    uint32_t high = c->ranges8.size ? Vector_last(&c->ranges8).end : Vector_last(&c->matches8);
    if (c->matches8.size) {
        low = min32(low, c->matches8.data[0]);
        high = max32(high, Vector_last(&c->matches8));
    }
    enum { bitTestFootprint = 64 };
    if (high - low < bitTestFootprint) return;
    c->latin1Table = Arena_allocate(arena, latin1TableSize);
    Vector_for(&c->matches8, i) c->latin1Table[c->matches8.data[i]] = 1;
    Vector_for(&c->ranges8, i) memset(c->latin1Table + c->ranges8.data[i].begin, 1, c->ranges8.data[i].end - c->ranges8.data[i].begin + 1);
}

CharacterClass *CharacterClassConstructor_charClass(CharacterClassConstructor *c)
{
    coalesceMatchesAndRanges(&c->matches8, &c->ranges8);
    coalesceMatchesAndRanges(&c->matches32, &c->ranges32);
    c->anyCharacter = !c->matches8.size && !c->matches32.size && c->ranges8.size == 1 && c->ranges32.size == 1 && !c->ranges8.data[0].begin && c->ranges8.data[0].end == 0xff
        && c->ranges32.data[0].begin == 0x100 && c->ranges32.data[0].end == UCHAR_MAX_VALUE;
    sortStrings(&c->strings);
    CharacterClass *result = Arena_allocate(c->arena, sizeof *result);
    result->strings = c->strings;
    result->matches8 = c->matches8;
    result->ranges8 = c->ranges8;
    result->matches32 = c->matches32;
    result->ranges32 = c->ranges32;
    result->anyCharacter = c->anyCharacter;
    result->characterWidths = characterWidths(result);
    buildLatin1TableIfBeneficial(c->arena, result);
    c->strings = (YarrTextVector){ 0 };
    c->matches8 = c->matches32 = (CharacterVector){ 0 };
    c->ranges8 = c->ranges32 = (CharacterRangeVector){ 0 };
    c->anyCharacter = false;
    return result;
}

CharacterClass *Yarr_invertedCharacterClass(Arena *arena, const CharacterClass *characterClass, YarrCompileMode mode)
{
    CharacterClassConstructor c;
    CharacterClassConstructor_init(&c, arena, false, mode);
    CharacterClassConstructor_appendInverted(&c, characterClass);
    return CharacterClassConstructor_charClass(&c);
}

#define VECTOR(name) { (void *)name, sizeof name / sizeof *name, sizeof name / sizeof *name }
#define RANGES(name, ...) static const CharacterRange name[] = { __VA_ARGS__ }
#define MATCHES(name, ...) static const uint32_t name[] = { __VA_ARGS__ }
/// 65,536 bytes each, as in JavaScriptCore, but filled when the class is first asked for: only the pages with a letter or with a question about one take memory.
static uint8_t wordcharData[tableSize], spacesData[tableSize];
static Lock tableLock;
static _Atomic bool tablesAreFilled;

RANGES(anyRanges8, { 0, 0xff });
RANGES(anyRanges32, { 0x100, UCHAR_MAX_VALUE });
MATCHES(newlineMatches8, '\n', '\r');
RANGES(newlineRanges32, { 0x2028, 0x2029 });
RANGES(digitsRanges8, { '0', '9' });
RANGES(nondigitsRanges8, { 0, '0' - 1 }, { '9' + 1, 0xff });
MATCHES(spacesMatches8, ' ', 0xa0);
RANGES(spacesRanges8, { '\t', '\r' });
MATCHES(spacesMatches32, 0x1680, 0x202f, 0x205f, 0x3000, 0xfeff);
RANGES(spacesRanges32, { 0x2000, 0x200a }, { 0x2028, 0x2029 });
RANGES(nonspacesRanges8, { 0, '\t' - 1 }, { '\r' + 1, ' ' - 1 }, { ' ' + 1, 0x9f }, { 0xa1, 0xff });
RANGES(nonspacesRanges32, { 0x100, 0x167f }, { 0x1681, 0x1fff }, { 0x200b, 0x2027 }, { 0x202a, 0x202e }, { 0x2030, 0x205e }, { 0x2060, 0x2fff }, { 0x3001, 0xfefe }, { 0xff00, UCHAR_MAX_VALUE });
MATCHES(wordcharMatches8, '_');
RANGES(wordcharRanges8, { '0', '9' }, { 'A', 'Z' }, { 'a', 'z' });
MATCHES(wordUnicodeIgnoreCaseMatches32, 0x017f, 0x212a);
MATCHES(nonwordcharMatches8, '`');
RANGES(nonwordcharRanges8, { 0, '0' - 1 }, { '9' + 1, 'A' - 1 }, { 'Z' + 1, '_' - 1 }, { 'z' + 1, 0xff });
RANGES(nonwordUnicodeIgnoreCaseRanges32, { 0x100, 0x17e }, { 0x180, 0x2129 }, { 0x212b, UCHAR_MAX_VALUE });

static const CharacterClass sharedCharacterClasses[SharedCharacterClass_Count] = {
    [SharedCharacterClass_any] = { .ranges8 = VECTOR(anyRanges8), .ranges32 = VECTOR(anyRanges32), .characterWidths = CharacterClassWidths_HasBothBMPAndNonBMP, .anyCharacter = true },
    [SharedCharacterClass_newline] = { .matches8 = VECTOR(newlineMatches8), .ranges32 = VECTOR(newlineRanges32), .characterWidths = CharacterClassWidths_HasBMPChars },
    [SharedCharacterClass_digits] = { .ranges8 = VECTOR(digitsRanges8), .characterWidths = CharacterClassWidths_HasBMPChars },
    [SharedCharacterClass_spaces] = { .matches8 = VECTOR(spacesMatches8), .ranges8 = VECTOR(spacesRanges8), .matches32 = VECTOR(spacesMatches32), .ranges32 = VECTOR(spacesRanges32),
        .table = (const char *)spacesData, .characterWidths = CharacterClassWidths_HasBMPChars },
    [SharedCharacterClass_wordchar] = { .matches8 = VECTOR(wordcharMatches8), .ranges8 = VECTOR(wordcharRanges8), .table = (const char *)wordcharData,
        .characterWidths = CharacterClassWidths_HasBMPChars },
    [SharedCharacterClass_wordUnicodeIgnoreCaseChar] = { .matches8 = VECTOR(wordcharMatches8), .ranges8 = VECTOR(wordcharRanges8), .matches32 = VECTOR(wordUnicodeIgnoreCaseMatches32),
        .characterWidths = CharacterClassWidths_HasBMPChars },
    [SharedCharacterClass_nondigits] = { .ranges8 = VECTOR(nondigitsRanges8), .ranges32 = VECTOR(anyRanges32), .characterWidths = CharacterClassWidths_HasBothBMPAndNonBMP },
    [SharedCharacterClass_nonspaces] = { .ranges8 = VECTOR(nonspacesRanges8), .ranges32 = VECTOR(nonspacesRanges32), .table = (const char *)spacesData, .tableInverted = true,
        .characterWidths = CharacterClassWidths_HasBothBMPAndNonBMP },
    [SharedCharacterClass_nonwordchar] = { .matches8 = VECTOR(nonwordcharMatches8), .ranges8 = VECTOR(nonwordcharRanges8), .ranges32 = VECTOR(anyRanges32), .table = (const char *)wordcharData,
        .tableInverted = true, .characterWidths = CharacterClassWidths_HasBothBMPAndNonBMP },
    [SharedCharacterClass_nonwordUnicodeIgnoreCaseChar] = { .matches8 = VECTOR(nonwordcharMatches8), .ranges8 = VECTOR(nonwordcharRanges8), .ranges32 = VECTOR(nonwordUnicodeIgnoreCaseRanges32),
        .characterWidths = CharacterClassWidths_HasBothBMPAndNonBMP },
};

static void fillTable(uint8_t *table, const CharacterClass *c)
{
    Vector_for(&c->matches8, i) table[c->matches8.data[i]] = 1;
    Vector_for(&c->ranges8, i) for (uint32_t ch = c->ranges8.data[i].begin; ch <= c->ranges8.data[i].end; ch++) table[ch] = 1;
    Vector_for(&c->matches32, i) table[c->matches32.data[i]] = 1;
    Vector_for(&c->ranges32, i) for (uint32_t ch = c->ranges32.data[i].begin; ch <= c->ranges32.data[i].end; ch++) table[ch] = 1;
}

const CharacterClass *Yarr_sharedCharacterClass(SharedCharacterClass which)
{
    const CharacterClass *result = &sharedCharacterClasses[which];
    if (result->table && !atomic_load_explicit(&tablesAreFilled, memory_order_acquire)) {
        Lock_lock(&tableLock);
        fillTable(wordcharData, &sharedCharacterClasses[SharedCharacterClass_wordchar]);
        fillTable(spacesData, &sharedCharacterClasses[SharedCharacterClass_spaces]);
        atomic_store_explicit(&tablesAreFilled, true, memory_order_release);
        Lock_unlock(&tableLock);
    }
    return result;
}

/// The place of `name` in a table of names; each entry is a list with commas.
static uint32_t findName(const char *names, const char *name)
{
    size_t length = strlen(name);
    uint32_t index = 0;
    for (const char *entry = names; *entry; index++) {
        const char *part = entry;
        while (true) {
            size_t size = strcspn(part, ",");
            if (size == length && !memcmp(part, name, length)) return index;
            part += size;
            if (!*part) break;
            part++;
        }
        entry = part + 1;
    }
    return NoCharacterClassID;
}
static uint32_t firstCategory(void) { return BaseUnicodePropertyID + yarrNumberOfBinaryProperties; }
static uint32_t firstScript(void) { return firstCategory() + yarrNumberOfGeneralCategories; }
static uint32_t firstExtension(void) { return firstScript() + yarrNumberOfScripts; }
static uint32_t firstSequence(void) { return firstExtension() + yarrNumberOfScripts; }

uint32_t Yarr_unicodeMatchPropertyValue(const char *name, const char *value)
{
    const char *names;
    uint32_t first;
    if (!strcmp(name, "Script") || !strcmp(name, "sc")) names = yarrScriptNames, first = firstScript();
    else if (!strcmp(name, "Script_Extensions") || !strcmp(name, "scx")) names = yarrScriptNames, first = firstExtension();
    else if (!strcmp(name, "General_Category") || !strcmp(name, "gc")) names = yarrGeneralCategoryNames, first = firstCategory();
    else return NoCharacterClassID;
    uint32_t index = findName(names, value);
    return index == NoCharacterClassID ? index : first + index;
}

uint32_t Yarr_unicodeMatchProperty(const char *value, YarrCompileMode mode)
{
    uint32_t index = findName(yarrBinaryPropertyNames, value);
    if (index != NoCharacterClassID) return BaseUnicodePropertyID + index;
    index = findName(yarrGeneralCategoryNames, value);
    if (index != NoCharacterClassID) return firstCategory() + index;
    if (mode != CompileMode_UnicodeSets) return NoCharacterClassID;
    index = findName(yarrSequencePropertyNames, value);
    return index == NoCharacterClassID ? index : firstSequence() + index;
}

bool Yarr_characterClassMayContainStrings(uint32_t classID) { return classID >= firstSequence(); }

static uint32_t readNumber(const uint8_t **p)
{
    uint32_t value = 0;
    for (uint32_t shift = 0;; shift += 7) {
        uint8_t byte = *(*p)++;
        value |= (uint32_t)(byte & 0x7f) << shift;
        if (byte < 0x80) return value;
    }
}
static uint32_t readGeneralCategoryRun(const uint8_t **p, uint32_t *category)
{
    uint8_t byte = *(*p)++;
    *category = byte & 0x1f;
    return (byte >> 5 == 7 ? 7 + readNumber(p) : byte >> 5) + 1;
}

bool Yarr_hasBinaryProperty(uint32_t ch, const char *property)
{
    if (ch > UCHAR_MAX_VALUE) return false;
    const YarrBinaryProperty *found = &yarrBinaryProperties[findName(yarrBinaryPropertyNames, property)];
    const uint8_t *p = yarrGeneralCategoryRuns;
    uint32_t category;
    for (uint32_t end = 0; end <= ch;) end += readGeneralCategoryRun(&p, &category);
    bool result = found->categories >> category & 1;
    p = yarrBinaryPropertyRuns + found->exceptions;
    bool isException = false;
    for (uint32_t end = readNumber(&p); end <= ch; end += readNumber(&p)) isException = !isException;
    return result != isException;
}

/// Letters in rising order; neighbours become one range.
typedef struct Spans { Arena *arena; CharacterRangeVector ranges; } Spans;
static void Spans_add(Spans *s, uint32_t begin, uint32_t end)
{
    if (begin >= end) return;
    if (s->ranges.size && Vector_last(&s->ranges).end == begin) Vector_last(&s->ranges).end = end;
    else Vector_append(s->arena, &s->ranges, (CharacterRange){ begin, end });
}

static void addCategories(Spans *s, uint32_t mask)
{
    const uint8_t *p = yarrGeneralCategoryRuns, *end = p + yarrSizeOfGeneralCategoryRuns;
    for (uint32_t ch = 0; p < end;) {
        uint32_t category, length = readGeneralCategoryRun(&p, &category);
        if (mask >> category & 1) Spans_add(s, ch, ch + length);
        ch += length;
    }
}

static void addScript(Spans *s, uint32_t script)
{
    const uint8_t *p = yarrScriptRuns, *end = p + yarrSizeOfScriptRuns;
    for (uint32_t ch = 0; p < end;) {
        uint32_t runScript = *p++, length = readNumber(&p) + 1;
        if (runScript == script) Spans_add(s, ch, ch + length);
        ch += length;
    }
}

/// Lengths of the runs outside and inside by turns, over all letters.
static void addAlternatingRuns(Spans *s, const uint8_t *p)
{
    bool inside = false;
    for (uint32_t ch = 0; ch <= UCHAR_MAX_VALUE; inside = !inside) {
        uint32_t length = readNumber(&p);
        if (inside) Spans_add(s, ch, ch + length);
        ch += length;
    }
}

/// The letters that are in one of the two and not in both.
static void addDifference(Spans *s, const Spans *a, const Spans *b)
{
    uint32_t i = 0, j = 0, from = 0;
    bool inside = false;
    while (i < a->ranges.size * 2 || j < b->ranges.size * 2) {
#define POINT(of, k) ((k) >= (of)->ranges.size * 2 ? UINT32_MAX : (k) & 1 ? (of)->ranges.data[(k) / 2].end : (of)->ranges.data[(k) / 2].begin)
        uint32_t x = POINT(a, i), y = POINT(b, j), point = min32(x, y);
#undef POINT
        bool turns = false;
        if (x == point) turns = !turns, i++;
        if (y == point) turns = !turns, j++;
        if (!turns) continue;
        if (inside) Spans_add(s, from, point);
        from = point;
        inside = !inside;
    }
}

static void addScriptExtensions(Spans *s, uint32_t script)
{
    Spans plain = { s->arena, { 0 } };
    addScript(&plain, script);
    const uint8_t *p = yarrScriptExtensionRuns, *end = p + yarrSizeOfScriptExtensionRuns;
    uint32_t ch = 0, i = 0;
#define ADD_PLAIN(from, to) do { \
        while (i < plain.ranges.size && plain.ranges.data[i].end <= (from)) i++; \
        for (uint32_t k = i; k < plain.ranges.size && plain.ranges.data[k].begin < (to); k++) Spans_add(s, max32(plain.ranges.data[k].begin, (from)), min32(plain.ranges.data[k].end, (to))); \
    } while (0)
    while (p < end) {
        uint32_t begin = ch + readNumber(&p), last = begin + readNumber(&p) + 1;
        const uint8_t *list = yarrScriptExtensionLists + yarrScriptExtensionListStarts[*p++];
        ADD_PLAIN(ch, begin);
        if (memchr(list + 1, (int)script, list[0])) Spans_add(s, begin, last);
        ch = last;
    }
    ADD_PLAIN(ch, UCHAR_MAX_VALUE + 1);
#undef ADD_PLAIN
}

static void addSpans(CharacterClassConstructor *c, const Spans *s) { Vector_for(&s->ranges, i) addSortedRange(c, s->ranges.data[i].begin, s->ranges.data[i].end - 1); }

static void addSequences(CharacterClassConstructor *c, const YarrSequenceProperty *property)
{
    const uint8_t *p = yarrSequencePropertyRuns + property->texts;
    uint32_t before[16];
    for (uint32_t i = 0; i < property->count; i++) {
        uint32_t length = *p & 0xf;
        for (uint32_t j = *p++ >> 4; j < length; j++) {
            uint8_t byte = *p++;
            if (byte < 0x80) before[j] = yarrCommonEmojiLetters[byte];
            else if (byte == 0xff) {
                before[j] = p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16;
                p += 3;
            } else before[j] = (byte & 0x40 ? 0x1f000 : 0x2000) + ((uint32_t)(byte & 0x3f) << 8) + *p++;
        }
        struct YarrText text = { Arena_allocate(c->arena, length * sizeof(uint32_t)), length };
        memcpy(text.letters, before, length * sizeof(uint32_t));
        Vector_append(c->arena, &c->strings, text);
    }
    Spans letters = { c->arena, { 0 } };
    addAlternatingRuns(&letters, yarrSequencePropertyRuns + property->letters);
    addSpans(c, &letters);
}

CharacterClass *Yarr_createUnicodeCharacterClassFor(Arena *arena, uint32_t classID)
{
    CharacterClassConstructor c;
    CharacterClassConstructor_init(&c, arena, false, CompileMode_UnicodeSets);
    Spans spans = { arena, { 0 } };
    if (classID < firstCategory()) {
        const YarrBinaryProperty *property = &yarrBinaryProperties[classID - BaseUnicodePropertyID];
        Spans categories = { arena, { 0 } }, exceptions = { arena, { 0 } };
        addCategories(&categories, property->categories);
        addAlternatingRuns(&exceptions, yarrBinaryPropertyRuns + property->exceptions);
        addDifference(&spans, &categories, &exceptions);
    } else if (classID < firstScript()) addCategories(&spans, yarrGeneralCategoryMasks[classID - firstCategory()]);
    else if (classID < firstExtension()) addScript(&spans, classID - firstScript());
    else if (classID < firstSequence()) addScriptExtensions(&spans, classID - firstExtension());
    else {
        uint32_t index = classID - firstSequence();
        if (yarrSequenceProperties[index].count && index + 1 == yarrNumberOfSequenceProperties) for (uint32_t i = 0; i < index; i++) addSequences(&c, &yarrSequenceProperties[i]);
        else addSequences(&c, &yarrSequenceProperties[index]);
    }
    addSpans(&c, &spans);
    CharacterClass *result = CharacterClassConstructor_charClass(&c);
    result->latin1Table = NULL;
    result->anyCharacter = false;
    result->inCanonicalForm = true;
    return result;
}

const CharacterClass *Yarr_unicodeCharacterClass(Arena *arena, const char *name, const char *value, YarrCompileMode mode)
{
    uint32_t classID = value ? Yarr_unicodeMatchPropertyValue(name, value) : Yarr_unicodeMatchProperty(name, mode);
    return classID == NoCharacterClassID ? NULL : Yarr_createUnicodeCharacterClassFor(arena, classID);
}
