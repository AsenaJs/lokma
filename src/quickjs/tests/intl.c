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

static void agrees_with_the_engine(void)
{
    uint32_t marks = 0, starts = 0, continues = 0;
    for (uint32_t c = 0; c <= 0x10ffff; c++) {
        marks += Bun__isMark(c);
        starts += Bun__isIDStart(c);
        continues += Bun__isIDContinue(c);
    }
    CHECK(marks == 2543);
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
    { "counts what the regular expressions count", agrees_with_the_engine },
    { "normalizes each form", normalizes_each_form },
    { "keeps unpaired surrogates", keeps_unpaired_surrogates },
    { "says how much room it needs", says_how_much_room_it_needs })
