/// Follows bytecode/ExpressionInfo.cpp and ExpressionInfoInlines.h of JavaScriptCore (BSD), with line and column in place of the divot.
///
///       Extension: [ 11111b | 1b | offset:26                                 ]
///       AbsInstPC: [ 11111b | 0b | value:26                                  ]
///       MultiWide: [ 11110b | 1b | 111b | numFields:5 | fields[6]:18         ] [ value:32 ] ...
///         DuoWide: [ 11110b | 1b | field1:3 | value1:10 | field2:3 | value2:10 ]
///      SingleWide: [ 11110b | 0b | field:3 | value:23                        ]
///    ExtensionEnd: [ 11110b | 0b | 111b | 0:23                               ]
///           Basic: [ instPC:5 | line:4 | column:9 | start:7 | end:7          ]
///
/// An entry is any number of wide words and then one basic word; what they say is added up. Line and column are differences with a sign, start and end are not differences.
/// A chapter begins after 10,000 words with an AbsInstPC, where all differences begin at 0 again.
#include "bytecode.h"
#include <assert.h>
#include <stdlib.h>

typedef enum FieldID { FieldID_InstPC, FieldID_Line, FieldID_Column, FieldID_Start, FieldID_End } FieldID;

enum { numberOfFields = 5 };
enum { instPCBits = 5, lineBits = 4, columnBits = 9, startBits = 7, endBits = 7 };
_Static_assert(instPCBits + lineBits + columnBits + startBits + endBits == 32, "a basic word is full");
enum { lineBias = (1 << lineBits) / 2, columnBias = (1 << columnBits) / 2 };
enum { instPCShift = 32 - instPCBits, lineShift = instPCShift - lineBits, columnShift = lineShift - columnBits, startShift = columnShift - startBits, endShift = startShift - endBits };
enum { specialHeader = (1 << instPCBits) - 1, wideHeader = specialHeader - 1, maxInstPCValue = wideHeader - 1 };
enum { specialValueBits = 26, singleValueBits = 23, duoValueBits = 10, fullValueBits = 32, multiSizeBits = 5, fieldIDBits = 3 };
enum { invalidFieldID = (1 << fieldIDBits) - 1, fieldIDMask = invalidFieldID, multiSizeMask = (1 << multiSizeBits) - 1 };
enum { headerShift = 32 - instPCBits, multiBitShift = headerShift - 1, firstFieldIDShift = multiBitShift - fieldIDBits };
enum { duoFirstValueShift = firstFieldIDShift - duoValueBits, duoSecondFieldIDShift = duoFirstValueShift - fieldIDBits };
enum { multiSizeShift = firstFieldIDShift - multiSizeBits, multiFirstFieldShift = multiSizeShift - fieldIDBits };
enum { numberOfWordsBetweenChapters = 10000 };

typedef enum SortOrder { SortOrder_Single, SortOrder_Duo, SortOrder_Multi } SortOrder;
typedef struct Wide { uint32_t value; FieldID fieldID; SortOrder order; } Wide;

static uint32_t castUnsigned(uint32_t value, uint32_t bits) { return bits == 32 ? value : value & ((1u << bits) - 1); }
static int32_t castSigned(uint32_t value, uint32_t bits) { return (int32_t)(value << (32 - bits)) >> (32 - bits); }
static bool isSignedField(FieldID id) { return id == FieldID_Line || id == FieldID_Column; }
static uint32_t cast(FieldID id, uint32_t value, uint32_t bits) { return isSignedField(id) ? (uint32_t)castSigned(value, bits) : castUnsigned(value, bits); }
static bool fits(FieldID id, uint32_t value, uint32_t bits) { return cast(id, value, bits) == value; }

static bool isSpecial(uint32_t word) { return word >> headerShift == specialHeader; }
static bool isWideOrSpecial(uint32_t word) { return word >> headerShift >= wideHeader; }
static bool isMultiBit(uint32_t word) { return word >> multiBitShift & 1; }
static bool isAbsInstPC(uint32_t word) { return isSpecial(word) && !isMultiBit(word); }

static uint32_t encodeAbsInstPC(InstPC instPC) { return (uint32_t)specialHeader << headerShift | castUnsigned(instPC, specialValueBits); }
static uint32_t encodeExtension(uint32_t offset) {
    if (castUnsigned(offset, specialValueBits) != offset)
        crashBecauseMemoryIsExhausted("positions of a function");
    return (uint32_t)specialHeader << headerShift | 1u << multiBitShift | offset;
}
static uint32_t encodeExtensionEnd(void) { return (uint32_t)wideHeader << headerShift | (uint32_t)invalidFieldID << firstFieldIDShift; }
static uint32_t encodeSingle(FieldID id, uint32_t value) { return (uint32_t)wideHeader << headerShift | (uint32_t)id << firstFieldIDShift | castUnsigned(value, singleValueBits); }
static uint32_t encodeDuo(FieldID id1, uint32_t value1, FieldID id2, uint32_t value2) {
    return (uint32_t)wideHeader << headerShift | 1u << multiBitShift | (uint32_t)id1 << firstFieldIDShift | castUnsigned(value1, duoValueBits) << duoFirstValueShift
        | (uint32_t)id2 << duoSecondFieldIDShift | castUnsigned(value2, duoValueBits);
}
static uint32_t encodeMultiHeader(uint32_t count, const Wide *wides) {
    uint32_t word = (uint32_t)wideHeader << headerShift | 1u << multiBitShift | (uint32_t)invalidFieldID << firstFieldIDShift | count << multiSizeShift;
    uint32_t shift = multiFirstFieldShift;
    for (uint32_t i = 0; i < count; i++, shift -= fieldIDBits)
        word |= (uint32_t)wides[i].fieldID << shift;
    return word;
}

static void append(ExpressionInfoEncoder *e, uint32_t word) { Vector_append(e->arena, &e->encodedInfo, word); }

void ExpressionInfoEncoder_begin(ExpressionInfoEncoder *e, Arena *arena) { *e = (ExpressionInfoEncoder){ .arena = arena }; }

static bool comesBefore(const Wide *a, const Wide *b) { return a->order != b->order ? a->order < b->order : a->fieldID < b->fieldID; }

void ExpressionInfoEncoder_encode(ExpressionInfoEncoder *e, InstPC instPC, uint32_t line, uint32_t column, uint32_t startOffset, uint32_t endOffset) {
    assert(instPC >= e->entry.instPC);
    uint32_t currentIndex = e->encodedInfo.size;
    if (currentIndex - e->currentChapterStartIndex >= numberOfWordsBetweenChapters) {
        ExpressionInfoChapter chapter = { instPC, currentIndex };
        Vector_append(e->arena, &e->chapters, chapter);
        e->currentChapterStartIndex = currentIndex;
        uint32_t absInstPC = instPC < (1u << singleValueBits) - 1 ? instPC : (1u << singleValueBits) - 1;
        append(e, encodeAbsInstPC(absInstPC));
        e->entry = (ExpressionInfoEntry){ .instPC = absInstPC };
    }

    uint32_t diff[numberOfFields] = { instPC - e->entry.instPC, line - e->entry.line, column - e->entry.column, startOffset, endOffset };
    static const uint32_t bias[numberOfFields] = { 0, lineBias, columnBias, 0, 0 };
    static const uint32_t maximum[numberOfFields] = { maxInstPCValue, (1 << lineBits) - 1, (1 << columnBits) - 1, (1 << startBits) - 1, (1 << endBits) - 1 };
    Wide wides[numberOfFields];
    uint32_t numWides = 0;
    for (uint32_t id = 0; id < numberOfFields; id++) {
        if (diff[id] + bias[id] > maximum[id]) {
            wides[numWides++] = (Wide){ diff[id], (FieldID)id, SortOrder_Multi };
            diff[id] = 0;
        }
    }
    e->entry.instPC = instPC;
    e->entry.line = line;
    e->entry.column = column;

    uint32_t lastDuoIndex = numWides, numDuoWides = 0;
    for (uint32_t i = numWides; i--;) {
        if (fits(wides[i].fieldID, wides[i].value, duoValueBits)) {
            wides[i].order = SortOrder_Duo;
            numDuoWides++;
            lastDuoIndex = i;
        } else if (fits(wides[i].fieldID, wides[i].value, singleValueBits))
            wides[i].order = SortOrder_Single;
    }
    if (numDuoWides & 1)
        wides[lastDuoIndex].order = SortOrder_Single;
    for (uint32_t i = 1; i < numWides; i++) {
        Wide moved = wides[i];
        uint32_t k = i;
        for (; k && comesBefore(&moved, &wides[k - 1]); k--)
            wides[k] = wides[k - 1];
        wides[k] = moved;
    }

    for (uint32_t i = 0; i < numWides; i++) {
        const Wide *wide = &wides[i];
        if (wide->order == SortOrder_Single)
            append(e, encodeSingle(wide->fieldID, wide->value));
        else if (wide->order == SortOrder_Duo) {
            i++;
            append(e, encodeDuo(wide->fieldID, wide->value, wides[i].fieldID, wides[i].value));
        } else {
            append(e, encodeMultiHeader(numWides - i, wide));
            for (; i < numWides; i++)
                append(e, wides[i].value);
        }
    }
    append(e, diff[FieldID_InstPC] << instPCShift | (diff[FieldID_Line] + lineBias) << lineShift | (diff[FieldID_Column] + columnBias) << columnShift | diff[FieldID_Start] << startShift | diff[FieldID_End] << endShift);
}

/// Gives the first word of an entry a larger or smaller instPC. If it has no room, the word moves behind all others and an Extension stands in its place.
static void adjustInstPC(ExpressionInfoEncoder *e, uint32_t infoIndex, uint32_t delta) {
    uint32_t first = e->encodedInfo.data[infoIndex];
    uint32_t firstField = first >> firstFieldIDShift & fieldIDMask;
    bool isBasic = false;
    uint32_t island = e->encodedInfo.size;
    if (isSpecial(first)) {
        assert(!isMultiBit(first));
        uint32_t updated = castUnsigned(first, specialValueBits) + delta;
        if (fits(FieldID_InstPC, updated, specialValueBits)) {
            e->encodedInfo.data[infoIndex] = encodeAbsInstPC(updated);
            return;
        }
    } else if (isWideOrSpecial(first) && !isMultiBit(first)) {
        assert(firstField != invalidFieldID);
        uint32_t updated = castUnsigned(first, singleValueBits) + delta;
        if (firstField == FieldID_InstPC && fits(FieldID_InstPC, updated, singleValueBits)) {
            e->encodedInfo.data[infoIndex] = encodeSingle(FieldID_InstPC, updated);
            return;
        }
    } else if (isWideOrSpecial(first) && firstField != invalidFieldID) {
        uint32_t updated = castUnsigned(first >> duoFirstValueShift, duoValueBits) + delta;
        if (firstField == FieldID_InstPC && fits(FieldID_InstPC, updated, duoValueBits)) {
            e->encodedInfo.data[infoIndex] = encodeDuo(FieldID_InstPC, updated, (FieldID)(first >> duoSecondFieldIDShift & fieldIDMask), castUnsigned(first, duoValueBits));
            return;
        }
    } else if (isWideOrSpecial(first)) {
        if ((first >> multiFirstFieldShift & fieldIDMask) == FieldID_InstPC) {
            e->encodedInfo.data[infoIndex + 1] += delta;
            return;
        }
        uint32_t count = first >> multiSizeShift & multiSizeMask;
        append(e, first);
        for (uint32_t i = 1; i < count; i++) {
            append(e, e->encodedInfo.data[infoIndex + i]);
            e->encodedInfo.data[infoIndex + i] = encodeSingle(FieldID_InstPC, 0);
        }
        first = e->encodedInfo.data[infoIndex + count];
        e->encodedInfo.data[infoIndex + count] = encodeSingle(FieldID_InstPC, 0);
    } else {
        uint32_t updated = (first >> instPCShift) + delta;
        if (updated < maxInstPCValue) {
            e->encodedInfo.data[infoIndex] = castUnsigned(first, instPCShift) | updated << instPCShift;
            return;
        }
        isBasic = true;
    }
    e->encodedInfo.data[infoIndex] = encodeExtension(island - infoIndex);
    if (!isBasic)
        append(e, first);
    if (fits(FieldID_InstPC, delta, singleValueBits))
        append(e, encodeSingle(FieldID_InstPC, delta));
    else {
        Wide wide = { delta, FieldID_InstPC, SortOrder_Multi };
        append(e, encodeMultiHeader(1, &wide));
        append(e, delta);
    }
    append(e, isBasic ? first : encodeExtensionEnd());
}

typedef struct Decoder {
    ExpressionInfoEntry entry;
    const uint32_t *info;
    uint32_t endInfo, currentInfo, nextInfo;
    bool hasDecodedFirstEntry;
} Decoder;

/// Reads the next entry. False at the end, and if it lies behind `target`: then `entry` stays the one before.
static bool Decoder_decode(Decoder *d, bool hasTarget, InstPC target) {
    uint32_t current = d->currentInfo = d->nextInfo;
    if (current == d->endInfo)
        return false;
    uint32_t diff[numberOfFields] = { 0 };
    uint32_t word = d->info[current], saved = 0;
    bool isInExtension = false, hasAbsInstPC = false;
    InstPC currentInstPC = d->entry.instPC;
    while (isWideOrSpecial(word)) {
        uint32_t firstField = word >> firstFieldIDShift & fieldIDMask;
        if (isSpecial(word) && isMultiBit(word)) {
            assert(!isInExtension);
            saved = current;
            isInExtension = true;
            current += castUnsigned(word, specialValueBits) - 1;
        } else if (isSpecial(word)) {
            hasAbsInstPC = true;
            currentInstPC = 0;
            memset(diff, 0, sizeof diff);
            diff[FieldID_InstPC] = castUnsigned(word, specialValueBits);
        } else if (firstField == invalidFieldID && !isMultiBit(word)) {
            assert(isInExtension);
            current = saved;
            isInExtension = false;
        } else if (firstField == invalidFieldID) {
            uint32_t count = word >> multiSizeShift & multiSizeMask, shift = multiFirstFieldShift;
            for (uint32_t i = 0; i < count; i++, shift -= fieldIDBits)
                diff[word >> shift & fieldIDMask] += d->info[++current];
        } else if (isMultiBit(word)) {
            FieldID second = (FieldID)(word >> duoSecondFieldIDShift & fieldIDMask);
            diff[firstField] += cast((FieldID)firstField, word >> duoFirstValueShift, duoValueBits);
            diff[second] += cast(second, word, duoValueBits);
        } else
            diff[firstField] += cast((FieldID)firstField, word, singleValueBits);
        word = d->info[++current];
    }
    currentInstPC += diff[FieldID_InstPC] + (word >> instPCShift);
    bool isBehind = hasTarget && d->hasDecodedFirstEntry && currentInstPC > target;
    if (!isBehind) {
        d->hasDecodedFirstEntry = true;
        if (hasAbsInstPC)
            d->entry = (ExpressionInfoEntry){ 0 };
        d->entry.instPC = currentInstPC;
        d->entry.line += diff[FieldID_Line] + castUnsigned(word >> lineShift, lineBits) - lineBias;
        d->entry.column += diff[FieldID_Column] + castUnsigned(word >> columnShift, columnBits) - columnBias;
        d->entry.startOffset = diff[FieldID_Start] + castUnsigned(word >> startShift, startBits);
        d->entry.endOffset = diff[FieldID_End] + castUnsigned(word >> endShift, endBits);
    }
    d->nextInfo = (isInExtension ? saved : current) + 1;
    return !isBehind;
}

/// JavaScriptCore adjusts only one entry behind a label. Here as many entries as stand at the instruction of the label do not count as the one behind it.
void ExpressionInfoEncoder_remap(ExpressionInfoEncoder *e, uint32_t labelCount, const InstPC *labels, InstPC (*remap)(void *opaque, InstPC old), void *opaque) {
    if (!labelCount)
        return;
    assert(!e->numberOfEncodedInfoExtensions);
    uint32_t numEncodedInfo = e->encodedInfo.size, labelIndex = 0, cumulativeDelta = 0;
    InstPC currentLabel = labels[0], instPCAtLabel = 0;
    bool needToAdjustLabelAfter = false;
    Decoder d = { .info = e->encodedInfo.data, .endInfo = numEncodedInfo };
    while (Decoder_decode(&d, false, 0)) {
        bool isAbs = isAbsInstPC(d.info[d.currentInfo]), needRemap = isAbs;
        InstPC instPC = d.entry.instPC;
        if (instPC >= currentLabel) {
            needToAdjustLabelAfter = true;
            needRemap = true;
            instPCAtLabel = instPC;
            labelIndex++;
            currentLabel = labelIndex < labelCount ? labels[labelIndex] : UINT32_MAX;
        } else if (needToAdjustLabelAfter) {
            needToAdjustLabelAfter = instPC == instPCAtLabel;
            needRemap = true;
        }
        if (!needRemap)
            continue;
        if (isAbs)
            cumulativeDelta = 0;
        uint32_t delta = remap(opaque, instPC) - instPC - cumulativeDelta;
        if (delta) {
            adjustInstPC(e, d.currentInfo, delta);
            d.info = e->encodedInfo.data;
            cumulativeDelta += delta;
        }
    }
    e->numberOfEncodedInfoExtensions = e->encodedInfo.size - numEncodedInfo;
    Vector_for(&e->chapters, i)
        e->chapters.data[i].startInstPC = remap(opaque, e->chapters.data[i].startInstPC);
}

size_t ExpressionInfo_byteSize(const ExpressionInfo *info) {
    return sizeof *info + info->numberOfChapters * sizeof(ExpressionInfoChapter) + ((size_t)info->numberOfEncodedInfo + info->numberOfEncodedInfoExtensions) * sizeof(uint32_t);
}

static const ExpressionInfoChapter *chaptersOf(const ExpressionInfo *info) { return (const ExpressionInfoChapter *)(info + 1); }
static const uint32_t *encodedInfoOf(const ExpressionInfo *info) { return (const uint32_t *)(chaptersOf(info) + info->numberOfChapters); }

ExpressionInfo *ExpressionInfoEncoder_createExpressionInfo(const ExpressionInfoEncoder *e) {
    ExpressionInfo head = { NULL, e->chapters.size, e->encodedInfo.size - e->numberOfEncodedInfoExtensions, e->numberOfEncodedInfoExtensions };
    ExpressionInfo *info = malloc(ExpressionInfo_byteSize(&head));
    if (!info)
        crashBecauseMemoryIsExhausted("positions of a function");
    *info = head;
    if (e->chapters.size)
        memcpy((void *)chaptersOf(info), e->chapters.data, e->chapters.size * sizeof *e->chapters.data);
    if (e->encodedInfo.size)
        memcpy((void *)encodedInfoOf(info), e->encodedInfo.data, e->encodedInfo.size * sizeof *e->encodedInfo.data);
    return info;
}

typedef struct ExpressionInfoCacheEntry { InstPC instPC; bool isUsed; ExpressionInfoEntry entry; } ExpressionInfoCacheEntry;
struct ExpressionInfoCache { uint32_t size, capacity; ExpressionInfoCacheEntry entries[]; };

void ExpressionInfo_destroy(ExpressionInfo *info) {
    if (!info)
        return;
    free(info->cachedEntries);
    free(info);
}

static uint32_t findChapterEncodedInfoJustBelow(const ExpressionInfo *info, InstPC instPC) {
    const ExpressionInfoChapter *chapters = chaptersOf(info);
    uint32_t low = 0, high = info->numberOfChapters;
    while (low < high) {
        uint32_t middle = low + (high - low) / 2;
        if (chapters[middle].startInstPC <= instPC)
            low = middle + 1;
        else
            high = middle;
    }
    return low ? chapters[low - 1].startEncodedInfoIndex : 0;
}

static ExpressionInfoEntry decodeEntryForInstPC(const ExpressionInfo *info, InstPC instPC) {
    Decoder d = { .info = encodedInfoOf(info), .endInfo = info->numberOfEncodedInfo, .nextInfo = findChapterEncodedInfoJustBelow(info, instPC) };
    while (Decoder_decode(&d, true, instPC)) { }
    return d.entry;
}

static ExpressionInfoCacheEntry *placeInCache(struct ExpressionInfoCache *cache, InstPC instPC) {
    uint32_t mask = cache->capacity - 1, at = instPC * UINT32_C(0x9e3779b1) >> 7 & mask;
    while (cache->entries[at].isUsed && cache->entries[at].instPC != instPC)
        at = (at + 1) & mask;
    return &cache->entries[at];
}

static struct ExpressionInfoCache *growCache(struct ExpressionInfoCache *old) {
    uint32_t capacity = old ? old->capacity * 2 : 8;
    struct ExpressionInfoCache *cache = calloc(1, sizeof *cache + (size_t)capacity * sizeof *cache->entries);
    if (!cache)
        crashBecauseMemoryIsExhausted("positions of a function");
    cache->capacity = capacity;
    for (uint32_t i = 0; old && i < old->capacity; i++)
        if (old->entries[i].isUsed) {
            *placeInCache(cache, old->entries[i].instPC) = old->entries[i];
            cache->size++;
        }
    free(old);
    return cache;
}

ExpressionInfoEntry ExpressionInfo_entryForInstPC(ExpressionInfo *info, const Lock *lock, InstPC instPC) {
    assert(Lock_isHeld(lock));
    (void)lock;
    if (!info->cachedEntries || info->cachedEntries->size * 4 >= info->cachedEntries->capacity * 3)
        info->cachedEntries = growCache(info->cachedEntries);
    ExpressionInfoCacheEntry *place = placeInCache(info->cachedEntries, instPC);
    if (!place->isUsed) {
        *place = (ExpressionInfoCacheEntry){ instPC, true, decodeEntryForInstPC(info, instPC) };
        info->cachedEntries->size++;
    }
    return place->entry;
}
