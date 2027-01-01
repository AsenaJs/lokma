/// Yarr's interpreter (5.Y2) at its ends: a stop at each place where a match can take long, the limit of a compiler thread, the memory of repeated groups, a small stack, a broken memory, bytecode
/// relocation, and the time for a letter (`matchstress speed`).
#include "../../../jsc/yarr/YarrInternal.h"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#ifdef __linux__
#include <linux/perf_event.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

JSAtom Yarr_newAtom(JSGlobalObject *ctx, const uint32_t *letters, uint32_t length) { (void)ctx; (void)letters; (void)length; return 1; }
void Yarr_freeAtom(JSGlobalObject *ctx, JSAtom atom) { (void)ctx; (void)atom; }
static VMFields fields;
static VM *const vm = (VM *)&fields;
VMFields *VM_fields(VM *v) { (void)v; return &fields; }
static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec * 1e3 + (double)t.tv_nsec / 1e6;
}

static double deadline;
static uint64_t polls, stopAtPoll, blocks, bytes, failAtBlock, allBlocks;
bool Yarr_serveStop(VM *v)
{
    if (v != vm) abort();
    return ++polls == stopAtPoll || (deadline > 0 && now() > deadline);
}
void *Yarr_allocateNative(VM *v, size_t size)
{
    (void)v;
    if (++allBlocks == failAtBlock) return NULL;
    size_t *block = malloc(size + 16);
    if (!block) return NULL;
    *block = size;
    blocks++;
    bytes += size;
    return block + 2;
}
void Yarr_freeNative(VM *v, void *data)
{
    (void)v;
    if (!data) return;
    size_t *block = (size_t *)data - 2;
    blocks--;
    bytes -= *block;
    free(block);
}

static int failed;
static void expect(bool good, const char *what)
{
    if (good) return;
    failed++;
    printf("FAILED %s\n", what);
}

static BytecodePattern *compile(const char *text, const char *flagText)
{
    static const char all[] = "dgimsuvy";
    uint8_t flags = 0;
    for (; *flagText; flagText++) flags |= (uint8_t)(1 << (strchr(all, *flagText) - all));
    Arena arena;
    Arena_begin(&arena);
    YarrPattern pattern;
    YarrErrorCode error = YarrPattern_new((JSGlobalObject *)&fields, &pattern, &arena, text, (uint32_t)strlen(text), Char8, flags, IncludeSubpatterns, fields.softStackLimit);
    BytecodePattern *bytecode = error ? NULL : Yarr_byteCompile(vm, &pattern, &error);
    if (error) printf("%s: %s\n", text, Yarr_errorMessage(error)), failed++;
    YarrPattern_end((JSGlobalObject *)&fields, &pattern);
    Arena_end(&arena);
    return bytecode;
}

static void *repeated(const char *piece, uint32_t length, const char *end, YarrCharSize size)
{
    uint32_t pieceLength = (uint32_t)strlen(piece), endLength = (uint32_t)strlen(end);
    uint8_t *narrow = malloc(length);
    uint16_t *wide = malloc(length * 2);
    for (uint32_t i = 0; i < length; i++) wide[i] = narrow[i] = (uint8_t)(i + endLength < length ? piece[i % pieceLength] : end[i + endLength - length]);
    if (size == Char8) return free(wide), narrow;
    return free(narrow), wide;
}

/// Each takes seconds or years when nobody stops it.
static const struct { const char *pattern, *flags, *piece, *end; uint32_t length; size_t retryStart, retryEnd; } slow[] = {
    { "a*a*a*a*a*a*a*[bc]", "", "a", "", 400, 0, 4 },
    { "(a*)*b", "", "a", "", 40, 0, 4 },
    { "(?:a|a)*b", "", "a", "", 60, 0, 4 },
    { "(a|aa)+$", "", "a", "b", 90, JSRegExpNoMatch, 0 },
    { "^(?:(?:a+)+)+$", "", "a", "b", 60, JSRegExpNoMatch, 0 },
    { "(?=(a+)+b)", "i", "a", "", 50, 0, 0 },
    { "(?<=b(a+)+)c", "", "a", "c", 60, JSRegExpNoMatch, 0 },
    { "(a+)\\1\\1\\1+b", "", "a", "", 20000, JSRegExpNoMatch, 0 },
    { "(.*)(.*)(.*)(.*)x", "s", "a", "", 3000, JSRegExpNoMatch, 0 },
    { "(?:a?){60}a{60}b", "", "a", "", 80, JSRegExpNoMatch, 0 },
    { "(\\w+\\s?)+$", "u", "word ", "!", 4000, 0, 4 },
    { "[^]*[^]*[^]*b", "", "a", "", 100000, 0, 4 },
    { "(a+?)+?b", "", "a", "", 60, 0, 4 },
    { "(?:a+){2,30}b", "v", "a", "", 90, 0, 4 },
    { "[^b]*c", "", "a", "", 40000000, JSRegExpNoMatch, 0 },
    { "(?:[^b]c?)+", "", "a", "", 40000000, 0, 3 },
    { "(a*)\\1\\1\\1\\1b", "i", "aA", "", 30000000, 3, 4 },
};

/// Milliseconds that a match may go on behind its deadline.
#ifndef SLACK
#define SLACK 20
#endif
static void stops(void)
{
    for (size_t i = 0; i < sizeof slow / sizeof *slow; i++) {
        for (int size = Char8; size <= Char16; size++) {
            BytecodePattern *bytecode = compile(slow[i].pattern, slow[i].flags);
            void *text = repeated(slow[i].piece, slow[i].length, slow[i].end, (YarrCharSize)size);
            int32_t *output = malloc(BytecodePattern_offsetsSize(bytecode) * sizeof *output);
            JSRegExpResult error;
            double begin = now();
            deadline = begin + 100;
            MatchResult result = Yarr_interpret(vm, bytecode, text, (YarrCharSize)size, slow[i].length, 0, output, &error);
            double took = now() - begin;
            deadline = 0;
            if (error != JSRegExpResult_ErrorInternal || result.start != JSRegExpNoMatch || took > 100 + SLACK) printf("%s: error %d, %.0f ms\n", slow[i].pattern, error, took), failed++;
            expect(blocks == 1, "memory of a stopped match");
            for (uint64_t at = 1; at < 4; at++) {
                polls = 0;
                stopAtPoll = at;
                Yarr_interpret(vm, bytecode, text, (YarrCharSize)size, slow[i].length, 0, output, &error);
                expect(error == JSRegExpResult_ErrorInternal && polls == at, "a stop at once");
            }
            stopAtPoll = 0;
            result = Yarr_interpret(vm, bytecode, "aaab", Char8, 4, 0, output, &error);
            expect(error == JSRegExpResult_NoMatch && result.start == slow[i].retryStart && result.end == slow[i].retryEnd, "the same expression afterwards");
            free(output);
            free(text);
            BytecodePattern_free(vm, bytecode);
        }
    }
}

static JSRegExpResult matchOnce(const BytecodePattern *bytecode, const void *text, uint32_t length, const MatchingContextHolder *holder, MatchResult *result)
{
    JSRegExpResult error;
    *result = Yarr_interpretWith(holder, bytecode, text, Char8, length, 0, NULL, &error);
    return error;
}

static void ends(void)
{
    MatchingContextHolder main = { .vm = vm, .stackLimit = fields.softStackLimit, .matchFrom = MatchFrom_VMThread }, compiler = main, small = main;
    MatchResult result;
    compiler.matchFrom = MatchFrom_CompilerThread;
    BytecodePattern *bytecode = compile("(?:a|a)*b", "");
    char *text = repeated("a", 40, "", Char8);
    polls = 0;
    double begin = now();
    expect(matchOnce(bytecode, text, 40, &compiler, &result) == JSRegExpResult_ErrorHitLimit && result.start == JSRegExpNoMatch && !polls, "the limit of a compiler thread");
    printf("100 million turns: %.0f ms\n", now() - begin);
    BytecodePattern_free(vm, bytecode);
    free(text);

    enum { many = 8000000 };
    bytecode = compile("(?:a|b)*c", "");
    text = repeated("ab", many, "", Char8);
    expect(matchOnce(bytecode, text, many, &main, &result) == JSRegExpResult_ErrorNoMemory && blocks == 1, "128 MB of turns");
    expect(matchOnce(bytecode, text, 3000, &main, &result) == JSRegExpResult_NoMatch && result.start == JSRegExpNoMatch && blocks == 1, "fewer turns");
    for (uint64_t at = 1; at < 40; at += 3) {
        allBlocks = 0;
        failAtBlock = at;
        expect(matchOnce(bytecode, text, 10000, &main, &result) == JSRegExpResult_ErrorNoMemory && blocks == 1, "no memory");
    }
    failAtBlock = 0;
    BytecodePattern_free(vm, bytecode);
    free(text);

    char nested[2000] = "";
    for (int i = 0; i < 200; i++) strcat(nested, "(?:");
    strcat(nested, "a");
    for (int i = 0; i < 200; i++) strcat(nested, ")+");
    strcat(nested, "b");
    bytecode = compile(nested, "");
    expect(matchOnce(bytecode, "aab", 3, &main, &result) == JSRegExpResult_NoMatch && result.start == 0 && result.end == 3, "200 groups in each other");
    small.stackLimit = (char *)__builtin_frame_address(0) - 8000;
    expect(matchOnce(bytecode, "aab", 3, &small, &result) == JSRegExpResult_ErrorNoMemory && blocks == 1, "a small stack");
    BytecodePattern_free(vm, bytecode);

    failAtBlock = 1, allBlocks = 0;
    expect(!compile("[a-z]+", "i"), "no memory for the bytecode");
    failAtBlock = 0;

    bytecode = compile("(a\\1)(b)?", "");
    int32_t output[6] = { 7, 7, 7, 1, 1, 1 };
    JSRegExpResult error;
    Yarr_interpret(vm, bytecode, "aab", Char8, 3, 0, output, &error);
    expect(!error && output[0] == 0 && output[1] == 1 && output[2] == 0 && output[3] == 1 && output[4] == -1 && output[5] == -1, "what a match before has left");
    result = Yarr_interpret(vm, bytecode, "aab", Char8, 3, 4, output, &error);
    expect(!error && result.start == JSRegExpNoMatch, "a start behind the end");
    BytecodePattern_free(vm, bytecode);

    bytecode = compile("((?<x>[a-z])|(?<x>[0-9]))+\\k<x>", "");
    void *copyStorage = malloc(BytecodePattern_size(bytecode));
    BytecodePattern *copy = BytecodePattern_copyTo(bytecode, copyStorage);
    BytecodePattern_free(vm, bytecode);
    expect(matchOnce(copy, "a77", 3, &main, &result) == JSRegExpResult_NoMatch && result.start == 0 && result.end == 3, "relocated bytecode");
    free(copyStorage);

    bytecode = compile("a{400000}b{400000}", "");
    text = malloc(800000);
    memset(text, 'a', 400000);
    memset(text + 400000, 'b', 400000);
    polls = 0;
    stopAtPoll = 1;
    expect(matchOnce(bytecode, text, 800000, &main, &result) == JSRegExpResult_ErrorInternal && result.start == JSRegExpNoMatch && polls == 1, "consecutive runs poll");
    stopAtPoll = 0;
    expect(matchOnce(bytecode, text, 800000, &main, &result) == JSRegExpResult_NoMatch && result.start == 0 && result.end == 800000, "consecutive runs match");
    BytecodePattern_free(vm, bytecode);
    free(text);

    bytecode = compile("(?=(a)+)b", "");
    text = repeated("a", 3000, "", Char8);
    expect(matchOnce(bytecode, text, 3000, &main, &result) == JSRegExpResult_NoMatch && result.start == JSRegExpNoMatch && blocks == 1, "lookaround rewinds pool");
    BytecodePattern_free(vm, bytecode);
    free(text);

    bytecode = compile("(?:b(?:a){2})*", "");
    text = repeated("baa", 4500000, "", Char8);
    expect(matchOnce(bytecode, text, 4500000, &main, &result) == JSRegExpResult_NoMatch && result.start == 0 && result.end == 4500000 && blocks == 1, "terminal rewinds pool");
    BytecodePattern_free(vm, bytecode);
    free(text);

    bytecode = compile("(?=(?<x>a))b|a|(?<x>c)", "");
    int32_t namedOutput[8] = { 0 };
    result = Yarr_interpret(vm, bytecode, "a", Char8, 1, 0, namedOutput, &error);
    expect(error == JSRegExpResult_NoMatch && result.start == 0 && result.end == 1 && namedOutput[2] == -1 && namedOutput[3] == -1 && namedOutput[6] == 0, "assertion clears duplicate name selector");
    BytecodePattern_free(vm, bytecode);

    expect(!blocks && !bytes, "nothing left over");
}

/// Instructions of this thread so far, 0 where they cannot be counted.
static uint64_t instructions(void)
{
    uint64_t count = 0;
#ifdef __linux__
    static int counter;
    if (!counter) {
        struct perf_event_attr attributes = { .type = PERF_TYPE_HARDWARE, .size = sizeof attributes, .config = PERF_COUNT_HW_INSTRUCTIONS, .exclude_kernel = 1, .exclude_hv = 1 };
        counter = (int)syscall(SYS_perf_event_open, &attributes, 0, -1, -1, 0);
    }
    if (counter < 0 || read(counter, &count, sizeof count) != sizeof count) return 0;
#endif
    return count;
}

/// Instructions and the best time for a letter, all matches in texts of 4,000 letters.
static void speed(void)
{
    static const struct { const char *pattern, *flags; } rows[] = {
        { "\\d{4}-\\d{2}-\\d{2}", "" }, { "[a-z]+@[a-z]+\\.com", "i" }, { "foo|bar|quux", "" }, { "\\s+", "" }, { "(\\w+)\\s(\\w+)", "" }, { "\"(?:[^\"\\\\]|\\\\.)*\"", "" }, { "[^,]*,", "" }, { "x*y", "" },
        { "error", "i" }, { "\\p{Lu}\\w+", "u" }, { "(?<=\\s)\\w", "" }, { "^.*$", "m" },
    };
    static const char words[][12] = { "the ", "quick ", "Brown ", "fox, ", "2024-05-06 ", "a@b.com ", "\"quo\\\"te\" ", "bar\n", "zzz ", "Error: " };
    enum { size = 4000, texts = 50 };
    static uint8_t text[texts][size];
    uint32_t state = 1;
    for (int t = 0; t < texts; t++)
        for (int i = 0; i < size;) for (const char *w = words[(state = state * 1103515245 + 12345) >> 16 & 7 ? (state >> 20) % 10 : 0]; *w && i < size; w++) text[t][i++] = (uint8_t)*w;
    for (size_t r = 0; r < sizeof rows / sizeof *rows; r++) {
        BytecodePattern *bytecode = compile(rows[r].pattern, rows[r].flags);
        int32_t output[16];
        double best = 1e9;
        uint32_t matches = 0;
        uint64_t before = instructions();
        for (int round = 0; round < 20; round++) {
            double begin = now();
            matches = 0;
            for (int t = 0; t < texts; t++) {
                JSRegExpResult error;
                for (uint32_t from = 0; from <= size; matches++) {
                    MatchResult m = Yarr_interpret(vm, bytecode, text[t], Char8, size, from, output, &error);
                    if (m.start == JSRegExpNoMatch) break;
                    from = (uint32_t)m.end + (m.end == m.start);
                }
            }
            double took = now() - begin;
            if (took < best) best = took;
        }
        printf("%-28s %6.2f instructions, %6.2f ns a letter, %u matches, %zu bytes\n", rows[r].pattern, (double)(instructions() - before) / (20.0 * size * texts), best * 1e6 / (size * texts), matches, BytecodePattern_size(bytecode));
        BytecodePattern_free(vm, bytecode);
    }
}

int main(int argc, char **argv)
{
    fields.softStackLimit = (char *)__builtin_frame_address(0) - 4 * 1024 * 1024;
    if (argc > 1 && !strcmp(argv[1], "speed")) {
        speed();
        return 0;
    }
    setvbuf(stdout, NULL, _IOLBF, 0);
    if (argc < 2 || !strcmp(argv[1], "stops")) stops();
    if (argc < 2 || !strcmp(argv[1], "ends")) ends();
    puts(failed ? "matchstress: FAILED" : "matchstress: passed");
    return failed != 0;
}
