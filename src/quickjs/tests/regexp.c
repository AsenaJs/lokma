#define lre_realloc lre_realloc_of_the_engine
#include "harness.h"
#undef lre_realloc
#include "../regexp.c"
#include <pthread.h>

static _Thread_local long requests, failing;
static _Thread_local bool all_behind_fail;

/// The memory of the compiler and of the matcher. The request with the number `failing` finds none.
void *lre_realloc(void *opaque, void *ptr, size_t size)
{
    if (size && failing && (++requests == failing || (all_behind_fail && requests > failing)))
        return NULL;
    requests += size && !failing;
    return lre_realloc_of_the_engine(opaque, ptr, size);
}

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

void Bun__StackCheck__initialize(void)
{
}

void *Bun__StackCheck__getMaxStack(void)
{
    return NULL;
}

enum {
    NONE = 0,
    MOST_GROUPS = 65534,
};

static uint32_t offsets[2 * (MOST_GROUPS + 1)];
static uint32_t offsets_size;
static uint8_t refusal;

static RegexpPattern *compile8(const char *pattern, uint16_t flags)
{
    return Yarr__RegularExpression__compile(pattern, strlen(pattern), true, flags, &offsets_size, &refusal);
}

static uint32_t length16(const uint16_t *text)
{
    uint32_t n = 0;
    while (text[n])
        n++;
    return n;
}

static RegexpPattern *compile16(const uint16_t *pattern, uint16_t flags)
{
    return Yarr__RegularExpression__compile(pattern, length16(pattern), false, flags, &offsets_size, &refusal);
}

static bool exec8(RegexpPattern *re, const char *input, uint32_t start)
{
    return Yarr__RegularExpression__exec(re, input, strlen(input), true, start, offsets);
}

static bool exec16(RegexpPattern *re, const uint16_t *input, uint32_t start)
{
    return Yarr__RegularExpression__exec(re, input, length16(input), false, start, offsets);
}

static bool at(int group, uint32_t from, uint32_t to)
{
    return offsets[2 * group] == from && offsets[2 * group + 1] == to;
}

static void matches_and_captures(void)
{
    RegexpPattern *re = compile8("b(c)(x)?(?<n>d)", NONE);
    CHECK(re && refusal == 0 && offsets_size == 8);
    CHECK(exec8(re, "abcd", 0));
    CHECK(at(0, 1, 4) && at(1, 2, 3) && at(3, 3, 4));
    CHECK(offsets[4] == UINT32_MAX && offsets[5] == UINT32_MAX);
    CHECK(!exec8(re, "abc", 0));
    CHECK(!exec8(re, "abcd", 2));
    CHECK(!exec8(re, "abcd", 5));
    CHECK(Yarr__RegularExpression__matches(re, "xxbcd", 5, true));
    CHECK(!Yarr__RegularExpression__matches(re, "xx", 2, true));
    Yarr__RegularExpression__deinit(re);
}

static void follows_the_flags(void)
{
    RegexpPattern *re = compile8("B", NONE);
    CHECK(!exec8(re, "abc", 0));
    Yarr__RegularExpression__deinit(re);
    re = compile8("B", REGEXP_IGNORE_CASE);
    CHECK(exec8(re, "abc", 0) && at(0, 1, 2));
    Yarr__RegularExpression__deinit(re);
    re = compile8("b", REGEXP_STICKY);
    CHECK(!exec8(re, "abc", 0));
    CHECK(exec8(re, "abc", 1) && at(0, 1, 2));
    Yarr__RegularExpression__deinit(re);
    re = compile8("^b$", NONE);
    CHECK(!exec8(re, "a\nb", 0));
    Yarr__RegularExpression__deinit(re);
    re = compile8("^b$", REGEXP_MULTILINE);
    CHECK(exec8(re, "a\nb", 0) && at(0, 2, 3));
    Yarr__RegularExpression__deinit(re);
    re = compile8("a.b", NONE);
    CHECK(!exec8(re, "a\nb", 0));
    Yarr__RegularExpression__deinit(re);
    re = compile8("a.b", REGEXP_DOT_ALL | REGEXP_GLOBAL | REGEXP_HAS_INDICES);
    CHECK(exec8(re, "a\nb", 0));
    Yarr__RegularExpression__deinit(re);
    re = compile8("[\\p{L}--[a-z]]", REGEXP_UNICODE_SETS);
    CHECK(exec8(re, "aZ", 0) && at(0, 1, 2));
    Yarr__RegularExpression__deinit(re);
}

static void reads_both_widths(void)
{
    static const uint16_t smile[] = { 0xd83d, 0xde00, 0 };
    static const uint16_t in_brackets[] = { '[', 0xd83d, 0xde00, ']', 0 };
    static const uint16_t wide[] = { 'a', 0x3b1, 0x3b2, 0 };
    static const uint16_t greek[] = { '\\', 'p', '{', 'G', 'r', 'e', 'e', 'k', '}', '+', 0 };
    static const uint16_t script[] = { '\\', 'p', '{', 's', 'c', '=', 'G', 'r', 'e', 'k', '}', '+', 0 };
    RegexpPattern *re = compile8("^.$", NONE);
    CHECK(!exec16(re, smile, 0));
    Yarr__RegularExpression__deinit(re);
    re = compile8("^.$", REGEXP_UNICODE);
    CHECK(exec16(re, smile, 0) && at(0, 0, 2));
    Yarr__RegularExpression__deinit(re);
    re = compile16(smile, NONE);
    CHECK(exec16(re, smile, 0) && at(0, 0, 2));
    Yarr__RegularExpression__deinit(re);
    re = compile16(in_brackets, REGEXP_UNICODE);
    CHECK(exec16(re, smile, 0) && at(0, 0, 2));
    Yarr__RegularExpression__deinit(re);
    CHECK(!compile16(greek, REGEXP_UNICODE) && refusal == REGEXP_REFUSAL_UNKNOWN_PROPERTY);
    re = compile16(script, REGEXP_UNICODE);
    CHECK(exec16(re, wide, 0) && at(0, 1, 3));
    Yarr__RegularExpression__deinit(re);
    re = compile8("\xe9+", REGEXP_IGNORE_CASE);
    CHECK(exec8(re, "a\xc9\xe9z", 0) && at(0, 1, 3));
    Yarr__RegularExpression__deinit(re);
    static const uint16_t accents[] = { 0xc9, 0xe9, 0 };
    re = compile8("\xe9+", REGEXP_IGNORE_CASE);
    CHECK(exec16(re, accents, 0) && at(0, 0, 2));
    Yarr__RegularExpression__deinit(re);
    re = compile8("", NONE);
    CHECK(exec8(re, "", 0) && at(0, 0, 0));
    Yarr__RegularExpression__deinit(re);
}

static void says_why_it_refuses(void)
{
    CHECK(!compile8("(", NONE) && refusal == REGEXP_REFUSAL_SYNTAX);
    CHECK(!compile8("a{2,1}", NONE) && refusal == REGEXP_REFUSAL_SYNTAX);
    CHECK(!compile8("\\p{Nope}", REGEXP_UNICODE) && refusal == REGEXP_REFUSAL_UNKNOWN_PROPERTY);
    CHECK(!compile8("\\p{Script=Nope}", REGEXP_UNICODE) && refusal == REGEXP_REFUSAL_UNKNOWN_PROPERTY);
    static char many[3 * (MOST_GROUPS + 1) + 1];
    for (int i = 0; i <= MOST_GROUPS; i++)
        memcpy(many + 3 * i, "(a)", 3);
    CHECK(!compile8(many, NONE) && refusal == REGEXP_REFUSAL_TOO_LARGE);
    size_t depth = 200000;
    char *deep = malloc(2 * depth + 1);
    memset(deep, '(', depth);
    memset(deep + depth, ')', depth);
    deep[2 * depth] = 0;
    CHECK(!compile8(deep, NONE) && refusal != REGEXP_REFUSAL_NONE);
    memset(deep, '[', depth);
    CHECK(!compile8(deep, REGEXP_UNICODE_SETS) && refusal != REGEXP_REFUSAL_NONE);
    free(deep);
}

static void keeps_many_groups(void)
{
    static const int counts[] = { 100, 254, 255, 256, 300, MOST_GROUPS };
    static char pattern[3 * MOST_GROUPS + 2];
    static char input[MOST_GROUPS + 1];
    static uint16_t wide[MOST_GROUPS + 1];
    for (size_t c = 0; c < countof(counts); c++) {
        int count = counts[c];
        for (int i = 0; i < count; i++) {
            memcpy(pattern + 3 * i, "(a)", 3);
            input[i] = wide[i] = 'a';
        }
        pattern[3 * count] = input[count] = wide[count] = 0;
        RegexpPattern *re = compile8(pattern, NONE);
        CHECK(re && offsets_size == 2 * (uint32_t)(count + 1));
        for (int width = 0; width < 2; width++) {
            memset(offsets, 0, sizeof(offsets));
            CHECK(width ? exec16(re, wide, 0) : exec8(re, input, 0));
            CHECK(at(0, 0, count) && at(1, 0, 1) && at(count / 2, count / 2 - 1, count / 2) && at(count, count - 1, count));
        }
        Yarr__RegularExpression__deinit(re);
        strcpy(pattern + 3 * (count - 1), "(b)?");
        re = compile8(pattern, NONE);
        CHECK(exec8(re, input, 0) && at(count - 1, count - 2, count - 1) && at(count, UINT32_MAX, UINT32_MAX));
        Yarr__RegularExpression__deinit(re);
    }
}

/// Each round of a loop resets its groups. Those that are empty already take no memory, however many they are.
static void resets_many_groups_in_a_loop(void)
{
    enum { GROUPS = 4000, ROUNDS = 8000 };
    static char pattern[3 * GROUPS + 32], input[ROUNDS + 1];
    char *end = pattern + strlen(strcpy(pattern, "^(?:(a)|(b)|"));
    for (int i = 2; i < GROUPS; i++, end += 3)
        memcpy(end, "()c", 3);
    strcpy(end, "|x)*$");
    memset(input, 'x', ROUNDS);
    RegexpPattern *re = compile8(pattern, NONE);
    CHECK(re && offsets_size == 2 * (GROUPS + 1));
    CHECK(exec8(re, input, 0) && at(0, 0, ROUNDS) && at(1, UINT32_MAX, UINT32_MAX) && at(GROUPS, UINT32_MAX, UINT32_MAX));
    input[ROUNDS - 1] = 'b';
    input[ROUNDS - 2] = 'a';
    CHECK(exec8(re, input, 0) && at(1, UINT32_MAX, UINT32_MAX) && at(2, ROUNDS - 1, ROUNDS));
    Yarr__RegularExpression__deinit(re);
    re = compile8("(?:(a)|(b)|c)*?d|(?:(a)|b)+", NONE);
    CHECK(exec8(re, "abab", 0) && at(0, 0, 4) && at(1, UINT32_MAX, UINT32_MAX) && at(2, UINT32_MAX, UINT32_MAX) && at(3, UINT32_MAX, UINT32_MAX));
    CHECK(exec8(re, "aba", 0) && at(0, 0, 3) && at(3, 2, 3));
    Yarr__RegularExpression__deinit(re);
    re = compile8("(?:(a)|b)*ab", NONE);
    CHECK(exec8(re, "aabab", 0) && at(0, 0, 5) && at(1, UINT32_MAX, UINT32_MAX));
    CHECK(exec8(re, "baab", 0) && at(0, 0, 4) && at(1, 1, 2));
    Yarr__RegularExpression__deinit(re);
}

static void gives_up_on_a_match_that_takes_too_long(void)
{
    RegexpPattern *re = compile8("^(a|a)*$", NONE);
    CHECK(!exec8(re, "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaab", 0));
    CHECK(exec8(re, "aaaa", 0));
    Yarr__RegularExpression__deinit(re);
}

static void *search(void *unused)
{
    RegexpPattern *re;
    uint32_t size, found[4];
    uint8_t why;
    intptr_t wrong = 0;
    (void)unused;
    re = Yarr__RegularExpression__compile("a(b+)", 5, true, NONE, &size, &why);
    for (int i = 0; i < 200; i++) {
        if (!Yarr__RegularExpression__exec(re, "xxabbbx", 7, true, 0, found) || found[0] != 2 || found[3] != 6)
            wrong++;
    }
    Yarr__RegularExpression__deinit(re);
    return (void *)wrong;
}

static void searches_on_many_threads(void)
{
    pthread_t threads[8];
    for (int i = 0; i < 8; i++)
        pthread_create(&threads[i], NULL, search, NULL);
    for (int i = 0; i < 8; i++) {
        void *wrong;
        pthread_join(threads[i], &wrong);
        CHECK(!wrong);
    }
}

/// Each request for memory fails once alone, and once with all behind it. An expression is refused with these words, or it is the same program that it is with enough memory.
static void an_expression_is_whole_or_refused(void)
{
    static const struct { const char *text; int flags; } expressions[] = {
        { "[b-dx]+", 0 }, { ".{2,5}[b-dx]{3}(?:a|bc)*", 0 }, { "(?<!a)[^b]+$|\\bz??", 0 }, { "(z)(z)(z)(?<a>x)(z)(?<longer_than_all_the_others>y)\\k<a>", 0 },
        { "[\\u0100-\\u0200q]+\\s", LRE_FLAG_IGNORECASE }, { "\\D[\\W\\d]\\S+", LRE_FLAG_IGNORECASE | LRE_FLAG_UNICODE }, { "\\p{Lu}\\P{Script=Greek}", LRE_FLAG_IGNORECASE | LRE_FLAG_UNICODE },
        { "\\p{RGI_Emoji_Flag_Sequence}", LRE_FLAG_UNICODE_SETS }, { "\\p{Emoji_Keycap_Sequence}+", LRE_FLAG_UNICODE_SETS | LRE_FLAG_IGNORECASE },
        { "[\\q{abc|D|ef|}\\d]", LRE_FLAG_UNICODE_SETS | LRE_FLAG_IGNORECASE }, { "[[a-z]--c][[a-z]&&\\q{a|bc}]", LRE_FLAG_UNICODE_SETS },
    };
    char words[64];
    for (size_t i = 0; i < countof(expressions); i++) {
        const char *text = expressions[i].text;
        int whole_length, length, refused = 0, other = 0, wordless = 0;
        requests = 0;
        uint8_t *whole = lre_compile(&whole_length, words, sizeof(words), text, strlen(text), expressions[i].flags, ctx);
        long all = requests;
        CHECK(whole && all > 1);
        for (long at = 1; whole && at <= 2 * all; at++) {
            requests = 0;
            failing = (at + 1) / 2;
            all_behind_fail = at % 2;
            uint8_t *made = lre_compile(&length, words, sizeof(words), text, strlen(text), expressions[i].flags, ctx);
            failing = 0;
            refused += !made;
            wordless += !made && strcmp(words, "out of memory");
            other += made && (length != whole_length || memcmp(made, whole, length));
            lre_realloc(ctx, made, 0);
        }
        CHECK(refused > 0 && !other && !wordless);
        if (other || wordless)
            printf("     %s: %ld requests, %d times another program, %d times other words\n", text, all, other, wordless);
        lre_realloc(ctx, whole, 0);
    }
}

RUN_TESTS(
    { "matches and captures", matches_and_captures },
    { "follows the flags", follows_the_flags },
    { "reads both widths", reads_both_widths },
    { "says why it refuses", says_why_it_refuses },
    { "an expression is whole or refused", an_expression_is_whole_or_refused },
    { "keeps many groups", keeps_many_groups },
    { "resets many groups in a loop", resets_many_groups_in_a_loop },
    { "gives up on a match that takes too long", gives_up_on_a_match_that_takes_too_long },
    { "searches on many threads", searches_on_many_threads })
