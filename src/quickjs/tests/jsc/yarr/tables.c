/// Yarr's tables against libunicode.c itself, letter by letter: the letters that are the same with `i`, every name of \p{} with its letters and texts, and the ten fixed classes.
#include "../../../engine/libunicode.c"
#include "../../../jsc/yarr/YarrInternal.h"
#include <stdio.h>

enum { allLetters = 0x110000 };
static uint32_t failures, checks;
static uint8_t wanted[allLetters], got[allLetters];
#define EXPECT(condition, ...) do { checks++; if (!(condition) && failures++ < 20) { printf("tables.c:%d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static void *reallocate(void *opaque, void *data, size_t size)
{
    (void)opaque;
    if (!size) { free(data); return NULL; }
    return realloc(data, size);
}

static void lettersOf(const CharacterClass *c)
{
    memset(got, 0, sizeof got);
    Vector_for(&c->matches8, i) { EXPECT(c->matches8.data[i] < 0x100, "a wide letter in matches8"); got[c->matches8.data[i]]++; }
    Vector_for(&c->matches32, i) { EXPECT(c->matches32.data[i] > 0xff, "a narrow letter in matches32"); got[c->matches32.data[i]]++; }
    Vector_for(&c->ranges8, i) for (uint32_t ch = c->ranges8.data[i].begin; ch <= c->ranges8.data[i].end; ch++) got[ch]++;
    Vector_for(&c->ranges32, i) for (uint32_t ch = c->ranges32.data[i].begin; ch <= c->ranges32.data[i].end; ch++) got[ch]++;
    Vector_for(&c->ranges8, i) EXPECT(c->ranges8.data[i].end < 0x100 && (!i || c->ranges8.data[i].begin > c->ranges8.data[i - 1].end + 1), "ranges8 not sorted or not joined");
    Vector_for(&c->ranges32, i) EXPECT(c->ranges32.data[i].begin > 0xff && (!i || c->ranges32.data[i].begin > c->ranges32.data[i - 1].end + 1), "ranges32 not sorted or not joined");
}

static void compare(const char *name, const char *value, YarrCompileMode mode, const CharRange *range)
{
    Arena arena;
    Arena_begin(&arena);
    const CharacterClass *c = Yarr_unicodeCharacterClass(&arena, name, value, mode);
    EXPECT(c, "no class for %s=%s", name, value ? value : "");
    if (c) {
        memset(wanted, 0, sizeof wanted);
        for (int i = 0; i + 1 < range->len; i += 2) for (uint32_t ch = range->points[i]; ch < range->points[i + 1] && ch < allLetters; ch++) wanted[ch] = 1;
        lettersOf(c);
        uint32_t ch = 0;
        while (ch < allLetters && wanted[ch] == got[ch]) ch++;
        EXPECT(ch == allLetters, "%s=%s: U+%04X is %d, should be %d", name, value ? value : "", ch, got[ch], wanted[ch]);
    }
    Arena_end(&arena);
}

static const char *nextName(const char *p, char *name, const char **entry)
{
    size_t size = strcspn(p, ",");
    memcpy(name, p, size);
    name[size] = 0;
    *entry = p[size] ? NULL : p + size + 1;
    return p + size + 1;
}

typedef struct Texts { const CharacterClass *c; uint32_t count, found, letters; } Texts;
static void oneText(void *opaque, const uint32_t *text, int length)
{
    Texts *t = opaque;
    if (length == 1) { t->letters++; EXPECT(got[text[0]], "text U+%04X is missing", text[0]); return; }
    t->count++;
    Vector_for(&t->c->strings, i) if (t->c->strings.data[i].length == (uint32_t)length && !memcmp(t->c->strings.data[i].letters, text, (size_t)length * 4)) { t->found++; return; }
}

static void canonicalization(void)
{
    static int32_t canonical[allLetters];
    static uint32_t next[allLetters], first[allLetters];
    for (int isUnicode = 0; isUnicode < 2; isUnicode++) {
        uint32_t limit = isUnicode ? allLetters : 0x10000;
        memset(first, 0, sizeof first);
        for (uint32_t c = limit; c-- > 0;) { canonical[c] = lre_canonicalize(c, isUnicode); next[c] = first[canonical[c]]; first[canonical[c]] = c + 1; }
#define SAME(a, b) (isUnicode ? Yarr_areUnicodeCanonicallyEquivalent((a), (b)) : Yarr_areUCS2CanonicallyEquivalent((uint16_t)(a), (uint16_t)(b)))
        for (uint32_t c = 0; c < limit; c++) {
            uint32_t members = 0;
            for (uint32_t d = first[canonical[c]]; d; d = next[d - 1]) { members++; EXPECT(SAME(c, d - 1), "%d: U+%04X and U+%04X", isUnicode, c, d - 1); }
            const CanonicalizationRange *info = isUnicode ? Yarr_unicodeCanonicalRangeInfoFor(c) : Yarr_ucs2CanonicalRangeInfoFor(c);
            EXPECT(info->begin <= c && c <= info->end, "range of U+%04X", c);
            EXPECT((members == 1) == (info->type == CanonicalizeUnique) && (members > 2) == (info->type == CanonicalizeSet), "%d: type of U+%04X", isUnicode, c);
            for (int step = -40; step <= 40; step++) {
                uint32_t d = c + (uint32_t)step;
                if (d < limit) EXPECT(SAME(c, d) == (canonical[c] == canonical[d]), "%d: U+%04X against U+%04X", isUnicode, c, d);
            }
        }
    }
    for (uint32_t c = 0; c < 256; c++) EXPECT(latin1CanonicalizationTable[c] == lre_canonicalize(c, false), "latin1 U+%04X", c);
    EXPECT(!Yarr_areUCS2CanonicallyEquivalent(0x212a, 'k') && Yarr_areUnicodeCanonicallyEquivalent(0x212a, 'k'), "Kelvin");
    EXPECT(!Yarr_areUCS2CanonicallyEquivalent(0x17f, 's') && Yarr_areUnicodeCanonicallyEquivalent('S', 0x17f), "long s");
    EXPECT(!Yarr_areUCS2CanonicallyEquivalent(0xdf, 0x1e9e) && Yarr_areUnicodeCanonicallyEquivalent(0xdf, 0x1e9e), "sharp s");
}

int main(void)
{
    char name[128];
    const char *entry;
    for (const char *p = unicode_gc_name_table; *p;) {
        p = nextName(p, name, &entry);
        CharRange r;
        cr_init(&r, NULL, reallocate);
        unicode_general_category(&r, name);
        compare(name, NULL, CompileMode_Unicode, &r);
        compare("gc", name, CompileMode_Unicode, &r);
        cr_free(&r);
    }
    for (int isExtension = 0; isExtension < 2; isExtension++) {
        for (const char *p = unicode_script_name_table; *p;) {
            p = nextName(p, name, &entry);
            CharRange r;
            cr_init(&r, NULL, reallocate);
            unicode_script(&r, name, isExtension);
            compare(isExtension ? "Script_Extensions" : "sc", name, CompileMode_Unicode, &r);
            cr_free(&r);
        }
    }
    for (const char *p = unicode_prop_name_table; *p;) {
        p = nextName(p, name, &entry);
        CharRange r;
        cr_init(&r, NULL, reallocate);
        static const char *const leftOut[] = { "ID_Compat_Math_Start", "ID_Compat_Math_Continue", "Modifier_Combining_Mark", "MCM", "IDS_Unary_Operator", "IDSU" };
        bool isLeftOut = false;
        for (size_t i = 0; i < countof(leftOut); i++) isLeftOut |= !strcmp(name, leftOut[i]);
        if (isLeftOut) {
            Arena arena;
            Arena_begin(&arena);
            EXPECT(!Yarr_unicodeCharacterClass(&arena, name, NULL, CompileMode_Unicode), "%s is not in the standard", name);
            Arena_end(&arena);
        } else {
            unicode_prop(&r, name);
            compare(name, NULL, CompileMode_Unicode, &r);
        }
        cr_free(&r);
    }
    for (const char *p = unicode_sequence_prop_name_table; *p; p += strlen(p) + 1) {
        Arena arena;
        Arena_begin(&arena);
        EXPECT(!Yarr_unicodeCharacterClass(&arena, p, NULL, CompileMode_Unicode), "%s with u", p);
        Texts t = { Yarr_unicodeCharacterClass(&arena, p, NULL, CompileMode_UnicodeSets), 0, 0, 0 };
        lettersOf(t.c);
        uint32_t letters = 0;
        for (uint32_t c = 0; c < allLetters; c++) letters += got[c];
        CharRange r;
        cr_init(&r, NULL, reallocate);
        unicode_sequence_prop(p, oneText, &t, &r);
        cr_free(&r);
        EXPECT(t.count == t.found && t.count == t.c->strings.size && t.letters == letters, "%s: %u texts, %u found, %u ours; %u letters, %u ours", p, t.count, t.found, t.c->strings.size, t.letters, letters);
        Arena_end(&arena);
    }
    static const char *const names[] = { "ID_Start", "ID_Continue" };
    for (int k = 0; k < 2; k++) {
        CharRange r;
        cr_init(&r, NULL, reallocate);
        unicode_prop(&r, names[k]);
        for (int i = 0; i < r.len; i++) {
            uint32_t point = r.points[i];
            EXPECT(Yarr_hasBinaryProperty(point, names[k]) == !(i & 1), "%s at U+%04X", names[k], point);
            EXPECT(Yarr_hasBinaryProperty(point - 1, names[k]) == (i & 1), "%s at U+%04X", names[k], point - 1);
        }
        cr_free(&r);
    }
    const CharacterClass *spaces = Yarr_sharedCharacterClass(SharedCharacterClass_spaces), *words = Yarr_sharedCharacterClass(SharedCharacterClass_wordchar);
    lettersOf(spaces);
    for (uint32_t c = 0; c < allLetters; c++) EXPECT(got[c] == !!lre_is_space(c), "\\s U+%04X", c);
    for (uint32_t c = 0; c < 0x10000; c++) EXPECT(spaces->table[c] == !!lre_is_space(c), "table of \\s U+%04X", c);
    lettersOf(words);
    for (uint32_t c = 0; c < allLetters; c++) EXPECT(got[c] == (c < 0x80 && lre_is_word_byte((uint8_t)c)), "\\w U+%04X", c);
    for (uint32_t c = 0; c < 0x10000; c++) EXPECT(words->table[c] == (c < 0x80 && lre_is_word_byte((uint8_t)c)), "table of \\w U+%04X", c);
    static const int pairs[][2] = { { SharedCharacterClass_digits, SharedCharacterClass_nondigits }, { SharedCharacterClass_spaces, SharedCharacterClass_nonspaces },
        { SharedCharacterClass_wordchar, SharedCharacterClass_nonwordchar }, { SharedCharacterClass_wordUnicodeIgnoreCaseChar, SharedCharacterClass_nonwordUnicodeIgnoreCaseChar } };
    for (size_t i = 0; i < countof(pairs); i++) {
        lettersOf(Yarr_sharedCharacterClass(pairs[i][0]));
        memcpy(wanted, got, sizeof got);
        lettersOf(Yarr_sharedCharacterClass(pairs[i][1]));
        for (uint32_t c = 0; c < allLetters; c++) EXPECT(wanted[c] + got[c] == 1, "class %zu and its opposite, U+%04X", i, c);
    }
    canonicalization();
    printf("%u checks, %u wrong\n", checks, failures);
    return failures != 0;
}
