/// What `regexp.c` asks of libregexp.h, with Yarr behind it on the new core: a pattern that belongs to no realm. It stands in the place of engine/libregexp.c and brings what else the parser and the host
/// take from there (names, spaces). Ours, not JavaScriptCore's. Scripts and `glue/` have a RegExp and come through jsc/doors/regexp.c.
///
/// The "bytecode" is one block, Code and behind it the BytecodePattern with its own addresses. So it is not stored in a file (lre_check_bytecode says no) and not copied by hand but by lre_copyBytecode().
#define lre_compile libregexp_compile
#define lre_exec libregexp_exec
#define lre_get_alloc_count libregexp_get_alloc_count
#define lre_check_bytecode libregexp_check_bytecode
#define lre_get_capture_count libregexp_get_capture_count
#define lre_get_flags libregexp_get_flags
#define lre_get_groupnames libregexp_get_groupnames
#include "../../engine/libregexp.c"
#undef lre_compile
#undef lre_exec
#undef lre_get_alloc_count
#undef lre_check_bytecode
#undef lre_get_capture_count
#undef lre_get_flags
#undef lre_get_groupnames
#undef countof
#undef likely
#undef unlikely
#include "YarrInternal.h"
#include "../runtime/RegExpInternals.h"
#include <stdio.h>

typedef struct Code { uint32_t size, flags, captureCount, offsetsSize; } Code;
static const Code *codeOf(const uint8_t *buffer) { return (const Code *)(const void *)buffer; }
static const BytecodePattern *patternOf(const Code *code) { return (const BytecodePattern *)(const void *)(code + 1); }
void lre_copyBytecode(uint8_t *to, const uint8_t *from);

static uint32_t unitsOf(uint16_t *out, const uint8_t *p, const uint8_t *end, bool *isWide)
{
    uint32_t length = 0;
    while (p < end) {
        uint32_t c = utf8_decode_len(p, (size_t)(end - p), &p);
        *isWide |= c > 0xff;
        if (c > 0xffff) out[length++] = (uint16_t)(0xd7c0 + (c >> 10)), c = 0xdc00 | (c & 0x3ff);
        out[length++] = (uint16_t)c;
    }
    return length;
}

static uint8_t yarrFlagsOf(int flags)
{
    static const uint16_t pairs[][2] = { { LRE_FLAG_INDICES, YarrFlag_HasIndices }, { LRE_FLAG_GLOBAL, YarrFlag_Global }, { LRE_FLAG_IGNORECASE, YarrFlag_IgnoreCase }, { LRE_FLAG_MULTILINE, YarrFlag_Multiline },
        { LRE_FLAG_DOTALL, YarrFlag_DotAll }, { LRE_FLAG_UNICODE, YarrFlag_Unicode }, { LRE_FLAG_UNICODE_SETS, YarrFlag_UnicodeSets }, { LRE_FLAG_STICKY, YarrFlag_Sticky } };
    uint8_t out = 0;
    for (size_t i = 0; i < sizeof pairs / sizeof *pairs; i++) out |= flags & pairs[i][0] ? (uint8_t)pairs[i][1] : 0;
    return out;
}

/// Some errors keep libregexp's words: `regexp.c` tells its callers by them why a pattern was refused.
static const char *wordsOf(YarrErrorCode error)
{
    if (error == YarrError_Interrupted) return "interrupted";
    if (error == YarrError_TooManyDisjunctions || error == YarrError_PatternTooLarge || error == YarrError_OffsetTooLarge || error == YarrError_FrameTooLarge) return "stack overflow";
    if (error == YarrError_InvalidUnicodePropertyExpression) return "unknown unicode property";
    return Yarr_errorMessage(error);
}

/// `message`: "out of memory" and "interrupted" as in libregexp, otherwise the text that belongs behind "Invalid regular expression: ". No exception is left.
uint8_t *lre_compile(int *size, char *message, int messageSize, const char *text, size_t textLength, int flags, void *opaque)
{
    JSGlobalObject *ctx = opaque;
    const char *said = "out of memory";
    uint8_t *out = NULL;
    uint16_t *units = lre_realloc(ctx, NULL, textLength * 2 + 2);
    *size = 0;
    if (units) {
        bool isWide = false;
        uint32_t length = unitsOf(units, (const uint8_t *)text, (const uint8_t *)text + textLength, &isWide);
        for (uint32_t i = 0; !isWide && i < length; i++) ((uint8_t *)units)[i] = (uint8_t)units[i];
        Arena arena;
        Arena_begin(&arena);
        YarrPattern pattern;
        const void *stackLimit = ctx->rt->fields.softStackLimit;
        YarrErrorCode error = YarrPattern_new(ctx, &pattern, &arena, units, length, isWide ? Char16 : Char8, yarrFlagsOf(flags), IncludeSubpatterns, stackLimit);
        BytecodePattern *bytecode = NULL;
        if (!error) {
            bytecode = Yarr_byteCompileWith(ctx->rt, stackLimit, &pattern, &error);
            YarrPattern_end(ctx, &pattern);
        }
        if (error) said = wordsOf(error);
        if (bytecode) {
            const size_t all = sizeof(Code) + BytecodePattern_size(bytecode);
            if (all < INT32_MAX) out = lre_realloc(ctx, NULL, all);
            if (out) {
                *(Code *)(void *)out = (Code){ (uint32_t)all, (uint32_t)flags, pattern.numSubpatterns + 1, BytecodePattern_offsetsSize(bytecode) };
                BytecodePattern_copyTo(bytecode, out + sizeof(Code));
                *size = (int)all;
            }
            BytecodePattern_free(ctx->rt, bytecode);
        }
        Arena_end(&arena);
        lre_realloc(ctx, units, 0);
    }
    if (JS_HasException(ctx)) JS_FreeValue(ctx, JS_GetException(ctx));
    snprintf(message, (size_t)messageSize, "%s", out ? "" : said);
    return out;
}

/// `to` is aligned for a pointer and has as many bytes as lre_compile() said.
void lre_copyBytecode(uint8_t *to, const uint8_t *from)
{
    *(Code *)(void *)to = *codeOf(from);
    BytecodePattern_copyTo(patternOf(codeOf(from)), to + sizeof(Code));
}
int lre_get_alloc_count(const uint8_t *buffer) { return (int)codeOf(buffer)->offsetsSize; }
int lre_get_capture_count(const uint8_t *buffer) { return (int)codeOf(buffer)->captureCount; }
int lre_get_flags(const uint8_t *buffer) { return (int)codeOf(buffer)->flags; }
int lre_check_bytecode(const uint8_t *buffer, int length) { (void)buffer; (void)length; return -1; }

/// `capture` has lre_get_alloc_count() words of 8 bytes: Yarr writes its places of 4 bytes at the front of it, and they become addresses from the last one on.
void lre_capturesOf(uint8_t **capture, uint32_t count, const uint8_t *letters, int shift)
{
    for (uint32_t i = count; i--;) {
        int32_t at[2];
        memcpy(at, (char *)capture + sizeof at * (size_t)i, sizeof at);
        const bool took = at[0] >= 0 && at[1] >= 0;
        capture[2 * i + 1] = took ? (uint8_t *)(uintptr_t)letters + ((size_t)at[1] << shift) : NULL;
        capture[2 * i] = took ? (uint8_t *)(uintptr_t)letters + ((size_t)at[0] << shift) : NULL;
    }
}
int lre_exec(uint8_t **capture, const uint8_t *buffer, const uint8_t *letters, int start, int length, int type, void *opaque)
{
    const Code *code = codeOf(buffer);
    JSGlobalObject *ctx = opaque;
    uint32_t from = type ? Yarr_startOfWholeLetter((const uint16_t *)(const void *)letters, (uint32_t)length, (uint32_t)start, yarrFlagsOf((int)code->flags)) : (uint32_t)start;
    MatchResult result;
    JSRegExpResult error = RegExp_interpret(ctx, patternOf(code), letters, type ? Char16 : Char8, (uint32_t)length, from, (int32_t *)(void *)capture, &result);
    if (JS_HasException(ctx)) JS_FreeValue(ctx, JS_GetException(ctx));
    if (error) return error == JSRegExpResult_ErrorInternal ? LRE_RET_TIMEOUT : LRE_RET_MEMORY_ERROR;
    if (result.start == JSRegExpNoMatch) return 0;
    lre_capturesOf(capture, code->captureCount, letters, !!type);
    return 1;
}
