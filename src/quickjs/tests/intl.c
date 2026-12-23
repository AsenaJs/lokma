#include "harness.h"
#include "../glue/intl.c"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

enum { NFC, NFD, NFKC, NFKD };

static bool normalizes(uint8_t form, const uint16_t *text, size_t length, const uint16_t *expected, size_t expected_length)
{
    uint16_t out[32];
    memset(out, 0xaa, sizeof(out));
    int32_t written = Bun__normalizeUTF16(form, text, length, out, countof(out));
    return written == (int32_t)expected_length && !memcmp(out, expected, expected_length * sizeof(*out)) && out[expected_length] == 0xaaaa;
}

#define NORMALIZES(form, text, expected) \
    CHECK(normalizes(form, text, countof(text) - 1, expected, countof(expected) - 1))

static void knows_marks(void)
{
    CHECK(!Bun__isMark(0));
    CHECK(!Bun__isMark('a'));
    CHECK(!Bun__isMark(0x2ff));
    CHECK(Bun__isMark(0x300));
    CHECK(Bun__isMark(0x36f));
    CHECK(!Bun__isMark(0x370));
    CHECK(Bun__isMark(0x903));
    CHECK(Bun__isMark(0x20dd));
    CHECK(Bun__isMark(0xe0100));
    CHECK(Bun__isMark(0xe01ef));
    CHECK(!Bun__isMark(0xe01f0));
    CHECK(!Bun__isMark(0x10ffff));
    CHECK(!Bun__isMark(UINT32_MAX));
}

static void knows_unicode_18(void)
{
    CHECK(Bun__isMark(0x5c8) && Bun__isMark(0x1adf) && Bun__isMark(0x10ef9) && Bun__isMark(0x1d281) && !Bun__isMark(0x1d282));
    CHECK(holds("'\\u0277\\u{1df95}'.toUpperCase() === '\\ua7ddSS' && '\\ua7dd\\u{1df40}'.toLowerCase() === '\\u0277\\u{1df41}'"));
    CHECK(holds("'A\\u03a3\\u{1df40}'.toLowerCase() === 'a\\u03c3\\u{1df41}' && 'A\\u03a3\\u0558B'.toLowerCase() === 'a\\u03c3\\u0558b'"));
    CHECK(holds("'\\u0558\\u{1b123}'.normalize('NFKD') === '\\u0567\\u3053\\u3068' && '\\u{1dfff}'.normalize('NFKC') === '\\u{1df09}' && '\\u0558'.normalize('NFD') === '\\u0558'"));
    CHECK(holds("'a\\u0301\\u{1d25b}'.normalize('NFD') === 'a\\u{1d25b}\\u0301' && 'a\\u0301\\u1ade\\u0323'.normalize('NFD') === 'a\\u0323\\u0301\\u1ade'"));
    CHECK(holds("!/\\p{M}/u.test('\\u05c8') && !/\\ua7dd/iu.test('\\u0277') && !/\\p{Cased}/u.test('\\u{1df95}')"));
}

static void agrees_with_the_engine(void)
{
    uint32_t marks = 0, starts = 0, continues = 0;
    for (uint32_t c = 0; c <= 0x10ffff; c++) {
        marks += Bun__isMark(c);
        starts += Bun__isIDStart(c);
        continues += Bun__isIDContinue(c);
    }
    CHECK(marks == 2543 + 37);
    CHECK(starts == 145916);
    CHECK(continues == 149240);
}

static void normalizes_each_form(void)
{
    NORMALIZES(NFC, u"u\x0308", u"\x00fc");
    NORMALIZES(NFD, u"\x00fc", u"u\x0308");
    NORMALIZES(NFC, u"\xfb01", u"\xfb01");
    NORMALIZES(NFKC, u"\xfb01", u"fi");
    NORMALIZES(NFKD, u"\x1e9b\x0323", u"s\x0323\x0307");
    NORMALIZES(NFC, u"", u"");
    NORMALIZES(NFC, u"\x1100\x1161", u"\xac00");
    NORMALIZES(NFD, u"\xd834\xdd5e", u"\xd834\xdd57\xd834\xdd65");
}

static void composes_syllables_with_trailing_consonants_only(void)
{
    NORMALIZES(NFC, u"\xac00\x11a7", u"\xac00\x11a7");
    NORMALIZES(NFKC, u"\x1100\x1161\x11a7", u"\xac00\x11a7");
    NORMALIZES(NFC, u"\xac00\x11a8", u"\xac01");
    NORMALIZES(NFC, u"\xac00\x11c2", u"\xac1b");
    NORMALIZES(NFC, u"\xac00\x11c3", u"\xac00\x11c3");
    CHECK(holds("'\\uac00\\u11a7'.normalize() === '\\uac00\\u11a7'"));
}

/// Counts what is allocated, and refuses memory after `grants` allocations.
struct rationed {
    int grants;
    int live;
};

static void *rationed_realloc(void *opaque, void *memory, size_t size)
{
    struct rationed *rationed = opaque;
    if (size && rationed->grants-- <= 0)
        return NULL;
    rationed->live += (size != 0) - (memory != NULL);
    return intl_realloc(NULL, memory, size);
}

static void keeps_nothing_when_memory_is_refused(void)
{
    static const uint32_t text[] = { 0xfc, 0xfc, 0xfc };
    for (int grants = 0; grants < 2; grants++) {
        struct rationed rationed = { grants, 0 };
        uint32_t *normalized;
        CHECK(unicode_normalize(&normalized, text, countof(text), UNICODE_NFD, &rationed, rationed_realloc) == -1);
        CHECK(!normalized && rationed.live == 0);
    }
}

static void keeps_unpaired_surrogates(void)
{
    static const uint16_t text[] = { 0xd800, 'u', 0x308, 0xdc00, 0xd834, 0 };
    static const uint16_t expected[] = { 0xd800, 0xfc, 0xdc00, 0xd834, 0 };
    NORMALIZES(NFC, text, expected);
}

static void says_how_much_room_it_needs(void)
{
    uint16_t out[3] = { 7, 7, 7 };
    CHECK(Bun__normalizeUTF16(NFD, u"\x00fc\x00fc", 2, out, 3) == 4);
    CHECK(out[0] == 7 && out[1] == 7 && out[2] == 7);
    CHECK(Bun__normalizeUTF16(NFD, u"\x00fc", 1, out, 2) == 2);
    CHECK(out[0] == 'u' && out[1] == 0x308 && out[2] == 7);
    CHECK(Bun__normalizeUTF16(NFC, u"abc", 3, NULL, 0) == 3);
}

RUN_TESTS(
    { "knows marks", knows_marks },
    { "knows Unicode 18", knows_unicode_18 },
    { "counts what the regular expressions count", agrees_with_the_engine },
    { "normalizes each form", normalizes_each_form },
    { "composes syllables with trailing consonants only", composes_syllables_with_trailing_consonants_only },
    { "keeps nothing when memory is refused", keeps_nothing_when_memory_is_refused },
    { "keeps unpaired surrogates", keeps_unpaired_surrogates },
    { "says how much room it needs", says_how_much_room_it_needs })
