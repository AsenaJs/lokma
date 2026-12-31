/// Makes YarrTables.c out of the tables of libunicode.c: which letters are the same with `i`, and the letters, names and texts of \p{}. It takes the place of
/// yarr/YarrCanonicalizeUCS2.js, yarr/generateYarrCanonicalizeUnicode and yarr/generateYarrUnicodePropertyTables.py (BSD, two clauses).
/// Run by tables.sh; the result lies beside it and the test compares the two.
#include "../../engine/libunicode.c"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { allLetters = 0x110000, maxScripts = 256, maxProperties = 128, maxNames = 128 };

typedef struct Bytes { uint8_t *data; size_t size, capacity; } Bytes;
static void Bytes_add(Bytes *b, uint32_t value)
{
    if (b->size == b->capacity) {
        b->capacity = b->capacity ? b->capacity * 2 : 1024;
        b->data = realloc(b->data, b->capacity);
        if (!b->data) abort();
    }
    b->data[b->size++] = (uint8_t)value;
}
/// Seven bits a byte, the lowest first.
static void Bytes_addNumber(Bytes *b, uint32_t value)
{
    for (; value >= 0x80; value >>= 7) Bytes_add(b, (value & 0x7f) | 0x80);
    Bytes_add(b, value);
}
static void Bytes_print(const Bytes *b, const char *name)
{
    printf("const uint8_t %s[%zu] = {", name, b->size);
    for (size_t i = 0; i < b->size; i++) printf("%s%u,", i % 40 ? "" : "\n", b->data[i]);
    printf("\n};\n");
}

static void *reallocate(void *opaque, void *data, size_t size)
{
    (void)opaque;
    if (!size) { free(data); return NULL; }
    return realloc(data, size);
}
static void fill(uint8_t *letters, const CharRange *range)
{
    memset(letters, 0, allLetters);
    for (int i = 0; i + 1 < range->len; i += 2)
        for (uint32_t c = range->points[i]; c < range->points[i + 1] && c < allLetters; c++) letters[c] = 1;
}
static void must(int result, const char *name)
{
    if (result) { fprintf(stderr, "libunicode has no %s\n", name); exit(1); }
}
static void firstName(char *out, const char *names)
{
    size_t length = strcspn(names, ",");
    memcpy(out, names, length);
    out[length] = 0;
}

/// Properties of Unicode that the table of the standard (ECMA-262, "Binary Unicode property aliases") does not have.
static const char *const notInTheStandard[] = { "ID_Compat_Math_Start", "ID_Compat_Math_Continue", "Modifier_Combining_Mark", "IDS_Unary_Operator" };
static bool isInTheStandard(const char *names)
{
    char name[64];
    firstName(name, names);
    for (size_t i = 0; i < countof(notInTheStandard); i++) if (!strcmp(name, notInTheStandard[i])) return false;
    return true;
}

typedef struct Set { uint32_t members[8]; int size; } Set;
typedef struct Info { uint32_t type, value; } Info;
static const char *const typeNames[] = { "CanonicalizeUnique", "CanonicalizeSet", "CanonicalizeRangeLo", "CanonicalizeRangeHi", "CanonicalizeAlternatingAligned", "CanonicalizeAlternatingUnaligned" };

static void printCanonicalization(const char *prefix, const char *count, uint32_t limit, bool isUnicode)
{
    Set *sets = calloc(allLetters, sizeof *sets);
    Info *infos = calloc(limit, sizeof *infos);
    uint32_t *sizes = calloc(allLetters, sizeof *sizes);
    if (!sets || !infos || !sizes) abort();
    for (uint32_t c = 0; c < limit; c++) {
        Set *set = &sets[(uint32_t)lre_canonicalize(c, isUnicode)];
        if (set->size == 7) abort();
        set->members[set->size++] = c;
    }
    uint32_t numberOfSets = 0;
    for (uint32_t c = 0; c < allLetters; c++) {
        if (sets[c].size < 3) continue;
        printf("static const uint32_t YarrTables_%sSet%u[] = {", prefix, numberOfSets);
        for (int i = 0; i < sets[c].size; i++) printf(" 0x%x,", sets[c].members[i]);
        printf(" 0 };\n");
        sizes[c] = numberOfSets++;
    }
    printf("const uint32_t *const %sCharacterSetInfo[] = {", prefix);
    for (uint32_t i = 0; i < numberOfSets; i++) printf("%sYarrTables_%sSet%u,", i % 10 ? " " : "\n    ", prefix, i);
    printf("\n};\n");
    for (uint32_t c = 0; c < limit; c++) {
        uint32_t key = (uint32_t)lre_canonicalize(c, isUnicode);
        const Set *set = &sets[key];
        if (set->size == 1) continue;
        if (set->size > 2) { infos[c] = (Info){ 1, sizes[key] }; continue; }
        uint32_t lo = set->members[0], hi = set->members[1];
        if (hi - lo == 1) infos[c] = (Info){ lo & 1 ? 5 : 4, 0 };
        else infos[c] = (Info){ c == lo ? 2 : 3, hi - lo };
    }
    uint32_t ranges = 0;
    printf("const CanonicalizationRange %sRangeInfo[] = {\n", prefix);
    for (uint32_t c = 0; c < limit;) {
        uint32_t end = c;
        while (end + 1 < limit && infos[end + 1].type == infos[c].type && infos[end + 1].value == infos[c].value) end++;
        printf("    { 0x%04x, 0x%04x, 0x%04x, %s },\n", c, end, infos[c].value, typeNames[infos[c].type]);
        ranges++;
        c = end + 1;
    }
    printf("};\nconst size_t %s = %u;\n", count, ranges);
    free(sets);
    free(infos);
    free(sizes);
}

static uint8_t *category, *script, *letters;

static uint32_t printNames(const char *variable, const char *names, const char *before)
{
    uint32_t count = 0;
    printf("const char %s[] =\n", variable);
    if (before) { printf("    \"%s\\0\"\n", before); count++; }
    for (const char *p = names; *p; p += strlen(p) + 1) {
        if (!isInTheStandard(p)) continue;
        printf("    \"%s\\0\"\n", p);
        count++;
    }
    printf("    ;\n");
    return count;
}

static void addRuns(Bytes *out, const uint8_t *of)
{
    uint32_t last = 0;
    uint8_t inside = 0;
    for (uint32_t c = 0; c < allLetters; c++) {
        if (of[c] == inside) continue;
        Bytes_addNumber(out, c - last);
        last = c;
        inside = of[c];
    }
    Bytes_addNumber(out, allLetters - last);
}

typedef struct Text { uint32_t letters[16]; int length; } Text;
static Text *texts;
static uint32_t numberOfTexts;
static void addText(void *opaque, const uint32_t *buffer, int length)
{
    (void)opaque;
    if (length > 16 || length < 1) abort();
    texts = realloc(texts, (numberOfTexts + 1) * sizeof *texts);
    if (!texts) abort();
    memcpy(texts[numberOfTexts].letters, buffer, (size_t)length * 4);
    texts[numberOfTexts++].length = length;
}
static int compareTexts(const void *a, const void *b)
{
    const Text *x = a, *y = b;
    if (x->length != y->length) return y->length - x->length;
    for (int i = 0; i < x->length; i++)
        if (x->letters[i] != y->letters[i]) return x->letters[i] < y->letters[i] ? -1 : 1;
    return 0;
}

/// Sorted as CharacterClassConstructor sorts: the longest first, each once.
static void readTexts(const char *property)
{
    CharRange range;
    cr_init(&range, NULL, reallocate);
    numberOfTexts = 0;
    must(unicode_sequence_prop(property, addText, NULL, &range), property);
    cr_free(&range);
    qsort(texts, numberOfTexts, sizeof *texts, compareTexts);
    uint32_t kept = 0;
    for (uint32_t i = 0; i < numberOfTexts; i++) if (!kept || compareTexts(&texts[kept - 1], &texts[i])) texts[kept++] = texts[i];
    numberOfTexts = kept;
}

int main(void)
{
    category = calloc(1, allLetters);
    script = calloc(1, allLetters);
    letters = calloc(1, allLetters);
    if (!category || !script || !letters) abort();
    char name[64];

    printf("/// Made by generateYarrTables.c from quickjs-ng's libunicode.c (MIT licence, Unicode data); do not edit.\n#include \"YarrInternal.h\"\n\n");
    printCanonicalization("ucs2", "ucs2CanonicalizationRanges", 0x10000, false);
    printCanonicalization("unicode", "unicodeCanonicalizationRanges", allLetters, true);
    printf("const uint16_t latin1CanonicalizationTable[256] = {");
    for (uint32_t c = 0; c < 256; c++) printf("%s0x%x,", c % 16 ? " " : "\n    ", (uint32_t)lre_canonicalize(c, false));
    printf("\n};\n\n");

    uint32_t categories = 0;
    for (const char *p = unicode_gc_name_table; *p; p += strlen(p) + 1, categories++) {
        if (categories > UNICODE_GC_Co) continue;
        CharRange range;
        cr_init(&range, NULL, reallocate);
        firstName(name, p);
        must(unicode_general_category(&range, name), name);
        fill(letters, &range);
        for (uint32_t c = 0; c < allLetters; c++) if (letters[c]) category[c] = (uint8_t)categories;
        cr_free(&range);
    }
    Bytes runs = { 0 };
    for (uint32_t c = 0; c < allLetters;) {
        uint32_t end = c + 1;
        while (end < allLetters && category[end] == category[c]) end++;
        uint32_t length = end - c - 1;
        Bytes_add(&runs, category[c] | (length < 7 ? length : 7) << 5);
        if (length >= 7) Bytes_addNumber(&runs, length - 7);
        c = end;
    }
    Bytes_print(&runs, "yarrGeneralCategoryRuns");
    printf("const uint32_t yarrSizeOfGeneralCategoryRuns = %zu;\n", runs.size);

    printf("const uint32_t yarrGeneralCategoryMasks[] = {");
    categories = 0;
    for (const char *p = unicode_gc_name_table; *p; p += strlen(p) + 1, categories++) {
        CharRange range;
        cr_init(&range, NULL, reallocate);
        firstName(name, p);
        must(unicode_general_category(&range, name), name);
        fill(letters, &range);
        uint32_t mask = 0;
        for (uint32_t c = 0; c < allLetters; c++) if (letters[c]) mask |= 1u << category[c];
        for (uint32_t c = 0; c < allLetters; c++) if (letters[c] != (mask >> category[c] & 1)) abort();
        printf(" 0x%x,", mask);
        cr_free(&range);
    }
    printf(" };\n");
    printNames("yarrGeneralCategoryNames", unicode_gc_name_table, NULL);

    static uint8_t extensions[maxScripts][allLetters];
    uint32_t scripts = printNames("yarrScriptNames", unicode_script_name_table, "Unknown,Zzzz");
    uint32_t index = 0;
    for (const char *p = "Unknown"; index < scripts; index++) {
        for (int isExtension = 0; isExtension < 2; isExtension++) {
            CharRange range;
            cr_init(&range, NULL, reallocate);
            firstName(name, p);
            must(unicode_script(&range, name, isExtension), name);
            fill(letters, &range);
            if (isExtension) memcpy(extensions[index], letters, allLetters);
            else for (uint32_t c = 0; c < allLetters; c++) if (letters[c]) script[c] = (uint8_t)index;
            cr_free(&range);
        }
        p = index ? p + strlen(p) + 1 : unicode_script_name_table;
    }
    runs.size = 0;
    for (uint32_t c = 0; c < allLetters;) {
        uint32_t end = c + 1;
        while (end < allLetters && script[end] == script[c]) end++;
        Bytes_add(&runs, script[c]);
        Bytes_addNumber(&runs, end - c - 1);
        c = end;
    }
    Bytes_print(&runs, "yarrScriptRuns");
    printf("const uint32_t yarrSizeOfScriptRuns = %zu;\n", runs.size);

    Bytes lists = { 0 };
    uint32_t listStarts[256], numberOfLists = 0, last = 0;
    runs.size = 0;
    for (uint32_t c = 0; c < allLetters;) {
        uint8_t list[maxScripts];
        uint32_t size = 0;
        for (uint32_t s = 0; s < scripts; s++) if (extensions[s][c]) list[size++] = (uint8_t)s;
        uint32_t end = c + 1;
        for (; end < allLetters; end++) {
            uint32_t s = 0;
            while (s < scripts && extensions[s][end] == extensions[s][c] && script[end] == script[c]) s++;
            if (s < scripts) break;
        }
        if (size != 1 || list[0] != script[c]) {
            uint32_t found = 0;
            for (; found < numberOfLists; found++)
                if (lists.data[listStarts[found]] == size && !memcmp(lists.data + listStarts[found] + 1, list, size)) break;
            if (found == numberOfLists) {
                if (numberOfLists == 256) abort();
                listStarts[numberOfLists++] = (uint32_t)lists.size;
                Bytes_add(&lists, size);
                for (uint32_t i = 0; i < size; i++) Bytes_add(&lists, list[i]);
            }
            Bytes_addNumber(&runs, c - last);
            Bytes_addNumber(&runs, end - c - 1);
            Bytes_add(&runs, found);
            last = end;
        }
        c = end;
    }
    Bytes_print(&runs, "yarrScriptExtensionRuns");
    printf("const uint32_t yarrSizeOfScriptExtensionRuns = %zu;\n", runs.size);
    Bytes_print(&lists, "yarrScriptExtensionLists");
    printf("const uint16_t yarrScriptExtensionListStarts[] = {");
    for (uint32_t i = 0; i < numberOfLists; i++) printf("%s%u,", i % 20 ? " " : "\n    ", listStarts[i]);
    printf("\n};\n");

    uint32_t properties = printNames("yarrBinaryPropertyNames", unicode_prop_name_table, NULL);
    printf("const YarrBinaryProperty yarrBinaryProperties[] = {\n");
    runs.size = 0;
    for (const char *p = unicode_prop_name_table; *p; p += strlen(p) + 1) {
        if (!isInTheStandard(p)) continue;
        CharRange range;
        cr_init(&range, NULL, reallocate);
        firstName(name, p);
        must(unicode_prop(&range, name), name);
        fill(letters, &range);
        cr_free(&range);
        uint32_t mask = 0;
        for (uint32_t g = 0; g <= UNICODE_GC_Co; g++) {
            uint32_t with = 0, without = 0;
            for (uint32_t c = 0; c < allLetters; c++) {
                bool startsRun = !c || letters[c] != letters[c - 1] || category[c] != category[c - 1];
                if (category[c] == g && startsRun) { if (letters[c]) with++; else without++; }
            }
            if (with > without) mask |= 1u << g;
        }
        for (uint32_t c = 0; c < allLetters; c++) letters[c] ^= mask >> category[c] & 1;
        printf("    { 0x%x, %zu },\n", mask, runs.size);
        addRuns(&runs, letters);
    }
    printf("};\n");
    Bytes_print(&runs, "yarrBinaryPropertyRuns");

    uint32_t sequences = printNames("yarrSequencePropertyNames", unicode_sequence_prop_name_table, NULL);
    uint32_t *uses = calloc(allLetters, sizeof *uses);
    if (!uses) abort();
    for (const char *p = unicode_sequence_prop_name_table; *p; p += strlen(p) + 1) {
        if (!strcmp(p, "RGI_Emoji")) continue;
        readTexts(p);
        for (uint32_t i = 0; i < numberOfTexts; i++) for (int j = 0; j < texts[i].length; j++) if (texts[i].length > 1) uses[texts[i].letters[j]]++;
    }
    static uint32_t common[128];
    printf("const uint32_t yarrCommonEmojiLetters[128] = {");
    for (uint32_t i = 0; i < 128; i++) {
        uint32_t best = 0;
        for (uint32_t c = 1; c < allLetters; c++) if (uses[c] > uses[best]) best = c;
        common[i] = best;
        uses[best] = 0;
        printf("%s0x%x,", i % 16 ? " " : "\n    ", best);
    }
    printf("\n};\n");
    printf("const YarrSequenceProperty yarrSequenceProperties[] = {\n");
    runs.size = 0;
    uint8_t *anywhere = calloc(1, allLetters);
    if (!anywhere) abort();
    uint32_t total = 0;
    for (const char *p = unicode_sequence_prop_name_table; *p; p += strlen(p) + 1) {
        readTexts(p);
        memset(letters, 0, allLetters);
        for (uint32_t i = 0; i < numberOfTexts; i++) if (texts[i].length == 1) letters[texts[i].letters[0]] = 1;
        uint32_t count = 0;
        for (uint32_t i = 0; i < numberOfTexts; i++) count += texts[i].length > 1;
        if (!strcmp(p, "RGI_Emoji")) {
            if (count != total || memcmp(letters, anywhere, allLetters)) { fprintf(stderr, "RGI_Emoji is not the union of the others\n"); return 1; }
            printf("    { 0, 0, %u },\n", count);
            continue;
        }
        total += count;
        for (uint32_t c = 0; c < allLetters; c++) anywhere[c] |= letters[c];
        size_t start = runs.size;
        for (uint32_t i = 0; i < count; i++) {
            const Text *text = &texts[i];
            int same = 0;
            while (i && same < text->length && texts[i - 1].letters[same] == text->letters[same]) same++;
            Bytes_add(&runs, (uint32_t)text->length | (uint32_t)same << 4);
            for (int j = same; j < text->length; j++) {
                uint32_t c = text->letters[j], place = 0;
                while (place < 128 && common[place] != c) place++;
                if (place < 128) { Bytes_add(&runs, place); continue; }
                uint32_t base = c >= 0x1f000 && c < 0x20000 ? 0x1f000 : 0x2000;
                if (c < base || c - base >= 0x3f00) {
                    Bytes_add(&runs, 0xff);
                    for (int shift = 0; shift < 24; shift += 8) Bytes_add(&runs, c >> shift & 0xff);
                    continue;
                }
                Bytes_add(&runs, 0x80 | (base == 0x1f000 ? 0x40 : 0) | (c - base) >> 8);
                Bytes_add(&runs, c & 0xff);
            }
        }
        size_t singles = runs.size;
        addRuns(&runs, letters);
        printf("    { %zu, %zu, %u },\n", start, singles, count);
    }
    printf("};\n");
    Bytes_print(&runs, "yarrSequencePropertyRuns");
    printf("const uint32_t yarrNumberOfBinaryProperties = %u, yarrNumberOfGeneralCategories = %u, yarrNumberOfScripts = %u, yarrNumberOfSequenceProperties = %u;\n",
        properties, categories, scripts, sequences);
    return fflush(stdout) == EOF || ferror(stdout) ? EXIT_FAILURE : EXIT_SUCCESS;
}
