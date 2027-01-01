/// Patterns that are large, deep or broken. Nothing here may crash, loop or leave the arena larger than it should; what each must answer stands beside it. `stress speed`: microseconds for a pattern.
#include "../../../jsc/yarr/YarrInternal.h"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

static uint32_t failures, checks, atoms, polls, stopAtPoll;
JSAtom Yarr_newAtom(JSGlobalObject *ctx, const uint32_t *letters, uint32_t length) { (void)ctx; (void)letters; (void)length; return ++atoms; }
void Yarr_freeAtom(JSGlobalObject *ctx, JSAtom atom) { (void)ctx; (void)atom; atoms--; }
bool Yarr_isInterrupted(JSGlobalObject *ctx) { (void)ctx; return ++polls == stopAtPoll; }

static double now(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec * 1e6 + (double)t.tv_nsec / 1e3; }

static YarrErrorCode compile(const char *text, uint32_t length, uint8_t flags, size_t stack, YarrPattern *pattern, Arena *arena)
{
    char here;
    Arena_begin(arena);
    return YarrPattern_new((JSGlobalObject *)&here, pattern, arena, text, length, Char8, flags, IncludeSubpatterns, (const char *)__builtin_frame_address(0) - stack);
}

typedef struct Case { const char *before, *repeated, *middle, *repeatedAfter, *after; uint32_t times; uint8_t flags; YarrErrorCode wanted; } Case;
static void check(const Case *k)
{
    size_t size = strlen(k->before) + strlen(k->middle) + strlen(k->after) + (strlen(k->repeated) + strlen(k->repeatedAfter)) * k->times;
    char *text = malloc(size + 1), *p = text;
    if (!text) abort();
    p = stpcpy(p, k->before);
    for (uint32_t i = 0; i < k->times; i++) p = stpcpy(p, k->repeated);
    p = stpcpy(p, k->middle);
    for (uint32_t i = 0; i < k->times; i++) p = stpcpy(p, k->repeatedAfter);
    stpcpy(p, k->after);
    YarrPattern pattern;
    Arena arena;
    double start = now();
    YarrErrorCode error = compile(text, (uint32_t)size, k->flags, 256 * 1024, &pattern, &arena);
    double took = now() - start;
    checks++;
    bool isRight = error == k->wanted && took < 5e6 && arena.bytes < (size_t)700 << 20;
    if (!isRight) {
        failures++;
        printf("%s%s x %u: error %d, wanted %d; %.0f ms, %zu KB\n", k->before, k->repeated, k->times, error, k->wanted, took / 1000, arena.bytes >> 10);
    }
    YarrPattern_end((JSGlobalObject *)text, &pattern);
    Arena_end(&arena);
    free(text);
}

static uint32_t seed = 1;
static uint32_t rnd(uint32_t below) { seed ^= seed << 13; seed ^= seed >> 17; seed ^= seed << 5; return seed % below; }

static void broken(uint32_t rounds)
{
    static const char *const pieces[] = { "(", ")", "[", "]", "{", "}", "(?<", "(?<=", "(?<!", "(?=", "(?!", "(?:", "(?i-m:", "\\k<a>", "<a>", "\\p{", "Lu}", "\\u{", "\\u", "\\x", "\\c", "\\q{", "&&", "--", "-", "^", "$",
        "|", "*", "+", "?", "{2,", "9", "0", "\\1", "\\9", "\\", ".", "a", "k", "\xff", "\xe9", "\n", ",", "=", "<", ">", "\\b", "\\W", "\\p{RGI_Emoji}", "{4294967295}" };
    for (uint32_t round = 0; round < rounds; round++) {
        char text[512];
        uint32_t length = 0;
        for (uint32_t i = rnd(24); i--;) {
            if (!rnd(12)) { text[length++] = (char)rnd(256); continue; }
            const char *piece = pieces[rnd(sizeof pieces / sizeof *pieces)];
            memcpy(text + length, piece, strlen(piece));
            length += (uint32_t)strlen(piece);
        }
        static const uint8_t flags[] = { 0, YarrFlag_IgnoreCase, YarrFlag_Unicode, YarrFlag_UnicodeSets, YarrFlag_Unicode | YarrFlag_IgnoreCase, YarrFlag_UnicodeSets | YarrFlag_IgnoreCase, YarrFlag_Multiline,
            YarrFlag_Sticky | YarrFlag_DotAll };
        char *exact = malloc(length + !length);
        if (!exact) abort();
        memcpy(exact, text, length);
        YarrPattern pattern;
        Arena arena;
        uint8_t flag = flags[rnd(sizeof flags)];
        YarrErrorCode error = compile(exact, length, flag, 1024 * 1024, &pattern, &arena);
        YarrErrorCode syntax = Yarr_checkSyntax(NULL, exact, length, Char8, flag);
        checks++;
        if (syntax && syntax != error) { failures++; printf("syntax %d, tree %d: %.*s\n", syntax, error, (int)length, exact); }
        if (!syntax && error && error != YarrError_OffsetTooLarge && error != YarrError_NegatedClassSetMayContainStrings) { failures++; printf("only the tree says %d: %.*s\n", error, (int)length, exact); }
        YarrPattern_end((JSGlobalObject *)text, &pattern);
        Arena_end(&arena);
        free(exact);
    }
}

static void stops(void)
{
    char *text = malloc(100000);
    if (!text) abort();
    memset(text, 'a', 100000);
    YarrPattern pattern;
    Arena arena;
    for (stopAtPoll = 1; stopAtPoll < 30; stopAtPoll += 7) {
        polls = 0;
        YarrErrorCode error = compile(text, 100000, 0, 1024 * 1024, &pattern, &arena);
        checks++;
        if (error != (stopAtPoll <= 100000 / 4096 ? YarrError_Interrupted : YarrError_NoError) || Yarr_hasHardError(error)) { failures++; printf("stop %u: %d\n", stopAtPoll, error); }
        Arena_end(&arena);
    }
    stopAtPoll = 0;
    free(text);
}

static void speed(void)
{
    static const struct { const char *text; uint8_t flags; } patterns[] = { { "quoted", 0 }, { "(\\d{4})-(\\d\\d)-(\\d\\d)", 0 }, { "HELLO\\s+WORLD", YarrFlag_IgnoreCase }, { "name=(.*?)&", 0 },
        { "^(?:<[^>]*>)(?:\\s*;\\s*[^;\"\\s]+(?:=(\")?[^;\"\\s]*\\1)?)*$", 0 }, { "\\p{Lu}\\w+", YarrFlag_Unicode }, { "[\\p{L}--[a-z]]", YarrFlag_UnicodeSets }, { "\\p{RGI_Emoji}", YarrFlag_UnicodeSets },
        { "[\\u0100-\\uffff]", YarrFlag_IgnoreCase } };
    for (size_t i = 0; i < sizeof patterns / sizeof *patterns; i++) {
        uint32_t length = (uint32_t)strlen(patterns[i].text), rounds = 0;
        double start = now();
        size_t bytes = 0;
        while (now() - start < 100000) {
            YarrPattern pattern;
            Arena arena;
            compile(patterns[i].text, length, patterns[i].flags, 1024 * 1024, &pattern, &arena);
            bytes = arena.bytes;
            Arena_end(&arena);
            rounds++;
        }
        printf("%8.2f us %6zu KB  /%s/\n", (now() - start) / rounds, bytes >> 10, patterns[i].text);
    }
}

static void regressions(void)
{
    static const struct { const char *text; uint8_t flags; YarrErrorCode expected; } cases[] = {
        { "[\\q{ab|ab}--\\q{ab}]", YarrFlag_UnicodeSets, YarrError_NoError },
        { ".*(?=(a.))a.*", 0, YarrError_NoError },
        { "(?<x>a)|(?<x>b)", 0, YarrError_NoError },
        { "(a)(?<=\\1)b", 0, YarrError_NoError },
        { "[a\\d&&b]", YarrFlag_UnicodeSets, YarrError_NoError },
        { "[a&&\\db]", YarrFlag_UnicodeSets, YarrError_NoError },
        { "\\\xe9", YarrFlag_Unicode, YarrError_NoError },
        { "\\k<\\x61>", 0, YarrError_InvalidUnicodeEscape },
    };
    for (unsigned i = 0; i < sizeof cases / sizeof *cases; i++) {
        Arena arena;
        YarrPattern pattern;
        const char *text = cases[i].text;
        YarrErrorCode error = compile(text, (uint32_t)strlen(text), cases[i].flags, 1024 * 1024, &pattern, &arena);
        bool ok = error == cases[i].expected;
        if (ok && !error) {
            const PatternAlternative *a = pattern.body->alternatives.data[0];
            const PatternTerm *terms = a->terms.data;
            if (i == 0) ok = a->terms.size == 1 && terms[0].type == Term_CharacterClass && !CharacterClass_hasSingleCharacters(terms[0].characterClass) && !terms[0].characterClass->strings.size;
            if (i == 1) ok = a->terms.size == 4 && terms[1].type == Term_ParentheticalAssertion;
            if (i == 2) ok = pattern.numberOfNames == 1 && pattern.captureGroupNames[1] && pattern.captureGroupNames[1] == pattern.captureGroupNames[2];
            if (i == 3) ok = a->terms.size == 3 && terms[1].type == Term_ParentheticalAssertion && terms[1].parentheses.disjunction->alternatives.data[0]->terms.data[0].matchDirection == Match_Backward;
        }
        checks++;
        if (!ok) { failures++; printf("unexpected tree or error %d for %s\n", error, text); }
        YarrPattern_end((JSGlobalObject *)text, &pattern);
        Arena_end(&arena);
    }
}

int main(int argc, char **argv)
{
    if (argc > 1 && !strcmp(argv[1], "speed")) { speed(); return 0; }
    enum { u = YarrFlag_Unicode, v = YarrFlag_UnicodeSets, i = YarrFlag_IgnoreCase };
    static const Case cases[] = {
        { "", "(", "a", ")", "", 100, 0, YarrError_NoError },
        { "", "(", "a", ")", "", 32768, 0, YarrError_TooManyDisjunctions },
        { "", "(", "a", ")", "", 32769, 0, YarrError_TooManyCaptures },
        { "", "()", "", "", "", 32768, 0, YarrError_NoError },
        { "", "()", "", "", "\\32768", 32768, u, YarrError_NoError },
        { "", "(?:", "a", ")", "", 200000, 0, YarrError_TooManyDisjunctions },
        { "^", "(?:", "a", ")", "", 200000, 0, YarrError_TooManyDisjunctions },
        { "", "(?:^", "a", ")", "", 200000, 0, YarrError_TooManyDisjunctions },
        { "", "(?<=", "a", ")", "", 150000, 0, YarrError_TooManyDisjunctions },
        { "", "(?=", "a", ")", "", 200000, 0, YarrError_TooManyDisjunctions },
        { "", "(?i:", "a", ")", "", 200000, i, YarrError_TooManyDisjunctions },
        { "", "(?:", "a", ")+", "", 200000, 0, YarrError_TooManyDisjunctions },
        { "(?<=", "(?:", "a", ")+", ")", 40, 0, YarrError_NoError },
        { "", "(", "", "", "", 30000, 0, YarrError_MissingParentheses },
        { "", ")", "", "", "", 1000000, 0, YarrError_ParenthesesUnmatched },
        { "", "a", "", "", "", 1048576, 0, YarrError_NoError },
        { "", "a", "", "", "", 1048577, 0, YarrError_PatternTooLarge },
        { "[", "a", "", "", "]", 4000000, 0, YarrError_NoError },
        { "[", "a", "", "", "]", 4194303, 0, YarrError_PatternTooLarge },
        { "[\\d", "a", "", "", "]", 2000000, 0, YarrError_PatternTooLarge },
        { "", "a|", "", "", "", 500000, 0, YarrError_NoError },
        { "^(?:", "a|", "", "", ")", 500000, 0, YarrError_NoError },
        { "", "[", "a", "]", "", 100000, v, YarrError_NoError },
        { "", "[^", "a", "]", "", 100000, v, YarrError_NoError },
        { "[", "\\p{L}", "", "", "]", 2000, u | i, YarrError_NoError },
        { "[", "[\\p{L}--a]", "", "", "]", 1000, v, YarrError_NoError },
        { "", "\\p{RGI_Emoji}", "", "", "", 50, v, YarrError_NoError },
        { "", "(?<a>b)|", "", "", "", 30000, 0, YarrError_NoError },
        { "", "\\k<a>", "", "", "(?<a>b)", 100000, 0, YarrError_NoError },
        { "(?<=", "\\k<a>", "", "", "(?<a>b))", 100000, 0, YarrError_NoError },
        { "", "\\1", "", "", "", 300000, 0, YarrError_NoError },
        { "", "a{4294967294}", "", "", "", 1, 0, YarrError_NoError },
        { "", "a{4294967294}", "", "", "", 2, 0, YarrError_OffsetTooLarge },
        { "", "(?:a{65536}){65536}", "", "", "", 1, 0, YarrError_NoError },
        { "", "(?:a{4294967294})", "", "", "", 2, 0, YarrError_OffsetTooLarge },
        { "", "a{99999999999999999999}", "", "", "", 1, 0, YarrError_QuantifierTooLarge },
        { "", "\\u{", "", "", "", 100000, 0, YarrError_NoError },
        { "\\p{", "a", "", "", "}", 1000000, u, YarrError_InvalidUnicodePropertyExpression },
        { "(?<", "a", "", "", ">b)", 1000000, 0, YarrError_NoError },
        { "\\", "9", "", "", "", 1000000, 0, YarrError_NoError },
    };
    for (size_t k = 0; k < sizeof cases / sizeof *cases; k++) check(&cases[k]);
    if (atoms) { failures++; printf("%u atoms left\n", atoms); }
    regressions();
    stops();
    broken(argc > 1 ? (uint32_t)atoi(argv[1]) : 200000);
    if (atoms) { failures++; printf("%u atoms left after broken\n", atoms); }
    printf("%u checks, %u wrong\n", checks, failures);
    return failures != 0;
}
