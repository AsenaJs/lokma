#include "engine/cutils.h"
#include "engine/libregexp.h"
#include "engine/quickjs.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

void Bun__StackCheck__initialize(void);
void *Bun__StackCheck__getMaxStack(void);

enum {
    REGEXP_HAS_INDICES = 1 << 0,
    REGEXP_GLOBAL = 1 << 1,
    REGEXP_IGNORE_CASE = 1 << 2,
    REGEXP_MULTILINE = 1 << 3,
    REGEXP_DOT_ALL = 1 << 4,
    REGEXP_UNICODE = 1 << 5,
    REGEXP_UNICODE_SETS = 1 << 6,
    REGEXP_STICKY = 1 << 7,
};

enum {
    REGEXP_REFUSAL_NONE,
    REGEXP_REFUSAL_TOO_LARGE,
    REGEXP_REFUSAL_UNKNOWN_PROPERTY,
    REGEXP_REFUSAL_SYNTAX,
};

#define REGEXP_MAX_PATTERN (1u << 28)
#define REGEXP_STACK_RESERVE (128 * 1024)
#define REGEXP_STACK_UNKNOWN (256 * 1024)
#define REGEXP_MEMORY_LIMIT (256 * 1024 * 1024)
#define REGEXP_MATCH_POLLS 10000
#define REGEXP_INLINE_CAPTURES 64

typedef struct RegexpPattern {
    int captures;
    int registers;
    uint8_t bytecode[];
} RegexpPattern;

static size_t regexp_stack_budget(void)
{
    Bun__StackCheck__initialize();
    uintptr_t end = (uintptr_t)Bun__StackCheck__getMaxStack();
    uintptr_t here = (uintptr_t)__builtin_frame_address(0);
    if (!end)
        return REGEXP_STACK_UNKNOWN;
    return here > end + REGEXP_STACK_RESERVE ? here - end - REGEXP_STACK_RESERVE : 1;
}

static void regexp_drop_host(void *opaque)
{
    JSContext *ctx = opaque;
    JSRuntime *rt = JS_GetRuntime(ctx);
    JS_FreeContext(ctx);
    JS_FreeRuntime(rt);
}

static js_once_t regexp_once = JS_ONCE_INIT;

#ifdef _WIN32
static DWORD regexp_key;

static void WINAPI regexp_thread_ends(void *opaque)
{
    if (opaque)
        regexp_drop_host(opaque);
}

static void regexp_make_key(void)
{
    regexp_key = FlsAlloc(regexp_thread_ends);
}

static JSContext *regexp_kept_host(void)
{
    js_once(&regexp_once, regexp_make_key);
    return FlsGetValue(regexp_key);
}

static bool regexp_keep_host(JSContext *ctx)
{
    return FlsSetValue(regexp_key, ctx);
}
#else
static pthread_key_t regexp_key;

static void regexp_make_key(void)
{
    if (pthread_key_create(&regexp_key, regexp_drop_host))
        abort();
}

static JSContext *regexp_kept_host(void)
{
    js_once(&regexp_once, regexp_make_key);
    return pthread_getspecific(regexp_key);
}

static bool regexp_keep_host(JSContext *ctx)
{
    return !pthread_setspecific(regexp_key, ctx);
}
#endif

static JSContext *regexp_host(void)
{
    JSContext *ctx = regexp_kept_host();
    if (!ctx) {
        JSRuntime *rt = JS_NewRuntime();
        if (!rt)
            return NULL;
        ctx = JS_NewContextRaw(rt);
        if (!ctx) {
            JS_FreeRuntime(rt);
            return NULL;
        }
        JS_SetMemoryLimit(rt, REGEXP_MEMORY_LIMIT);
        if (!regexp_keep_host(ctx)) {
            regexp_drop_host(ctx);
            return NULL;
        }
    }
    JSRuntime *rt = JS_GetRuntime(ctx);
    JS_UpdateStackTop(rt);
    JS_SetMaxStackSize(rt, regexp_stack_budget());
    return ctx;
}

static int regexp_lre_flags(uint16_t flags)
{
    static const struct {
        uint16_t from;
        int to;
    } map[] = {
        { REGEXP_HAS_INDICES, LRE_FLAG_INDICES },
        { REGEXP_GLOBAL, LRE_FLAG_GLOBAL },
        { REGEXP_IGNORE_CASE, LRE_FLAG_IGNORECASE },
        { REGEXP_MULTILINE, LRE_FLAG_MULTILINE },
        { REGEXP_DOT_ALL, LRE_FLAG_DOTALL },
        { REGEXP_UNICODE, LRE_FLAG_UNICODE },
        { REGEXP_UNICODE_SETS, LRE_FLAG_UNICODE_SETS },
        { REGEXP_STICKY, LRE_FLAG_STICKY },
    };
    int out = 0;
    for (size_t i = 0; i < sizeof(map) / sizeof(map[0]); i++) {
        if (flags & map[i].from)
            out |= map[i].to;
    }
    return out;
}

static size_t regexp_put_utf8(uint8_t *out, uint32_t c)
{
    if (c < 0x80) {
        out[0] = c;
        return 1;
    }
    if (c < 0x800) {
        out[0] = 0xc0 | (c >> 6);
        out[1] = 0x80 | (c & 0x3f);
        return 2;
    }
    if (c < 0x10000) {
        out[0] = 0xe0 | (c >> 12);
        out[1] = 0x80 | ((c >> 6) & 0x3f);
        out[2] = 0x80 | (c & 0x3f);
        return 3;
    }
    out[0] = 0xf0 | (c >> 18);
    out[1] = 0x80 | ((c >> 12) & 0x3f);
    out[2] = 0x80 | ((c >> 6) & 0x3f);
    out[3] = 0x80 | (c & 0x3f);
    return 4;
}

static uint8_t *regexp_pattern_text(const void *characters, uint32_t length, bool is_8_bit, bool pairs, size_t *size)
{
    uint8_t *out = malloc((size_t)length * 3 + 1);
    if (!out)
        return NULL;
    size_t at = 0;
    if (is_8_bit) {
        const uint8_t *in = characters;
        for (uint32_t i = 0; i < length; i++)
            at += regexp_put_utf8(out + at, in[i]);
    } else {
        const uint16_t *in = characters;
        for (uint32_t i = 0; i < length; i++) {
            uint32_t c = in[i];
            if (pairs && c >= 0xd800 && c < 0xdc00 && i + 1 < length && in[i + 1] >= 0xdc00 && in[i + 1] < 0xe000)
                c = 0x10000 + ((c - 0xd800) << 10) + (in[++i] - 0xdc00);
            at += regexp_put_utf8(out + at, c);
        }
    }
    out[at] = 0;
    *size = at;
    return out;
}

static uint8_t regexp_refusal(const char *message)
{
    static const char *const too_large[] = {
        "out of memory",
        "stack overflow",
        "too many captures",
        "too many imbricated quantifiers",
        "too many named groups",
        "too many ranges",
    };
    for (size_t i = 0; i < sizeof(too_large) / sizeof(too_large[0]); i++) {
        if (!strcmp(message, too_large[i]))
            return REGEXP_REFUSAL_TOO_LARGE;
    }
    if (!strncmp(message, "unknown unicode", strlen("unknown unicode")))
        return REGEXP_REFUSAL_UNKNOWN_PROPERTY;
    return REGEXP_REFUSAL_SYNTAX;
}

RegexpPattern *Yarr__RegularExpression__compile(const void *characters, uint32_t length, bool is_8_bit, uint16_t flags, uint32_t *offsets_size, uint8_t *refusal)
{
    *refusal = REGEXP_REFUSAL_TOO_LARGE;
    if (length > REGEXP_MAX_PATTERN)
        return NULL;
    size_t size;
    uint8_t *text = regexp_pattern_text(characters, length, is_8_bit, flags & (REGEXP_UNICODE | REGEXP_UNICODE_SETS), &size);
    if (!text)
        return NULL;
    JSContext *ctx = regexp_host();
    if (!ctx) {
        free(text);
        return NULL;
    }
    char message[64];
    int bytecode_size;
    uint8_t *bytecode = lre_compile(&bytecode_size, message, sizeof(message), (const char *)text, size, regexp_lre_flags(flags), ctx);
    free(text);
    RegexpPattern *pattern = NULL;
    if (!bytecode) {
        *refusal = regexp_refusal(message);
    } else {
        pattern = malloc(sizeof(*pattern) + bytecode_size);
        if (pattern) {
            memcpy(pattern->bytecode, bytecode, bytecode_size);
            pattern->captures = lre_get_capture_count(pattern->bytecode);
            pattern->registers = lre_get_alloc_count(pattern->bytecode);
            *offsets_size = (uint32_t)pattern->captures * 2;
            *refusal = REGEXP_REFUSAL_NONE;
        }
        js_free_rt(JS_GetRuntime(ctx), bytecode);
    }
    return pattern;
}

static int regexp_give_up(JSContext *ctx, void *opaque)
{
    (void)ctx;
    int *polls = opaque;
    return --*polls < 0;
}

static int regexp_run(const RegexpPattern *pattern, const void *characters, uint32_t length, bool is_8_bit, uint32_t start, uint32_t *offsets)
{
    if (start > length || length > INT32_MAX)
        return 0;
    uint8_t *inline_capture[REGEXP_INLINE_CAPTURES];
    uint8_t **capture = inline_capture;
    if (pattern->registers > REGEXP_INLINE_CAPTURES) {
        capture = malloc((size_t)pattern->registers * sizeof(*capture));
        if (!capture)
            return LRE_RET_MEMORY_ERROR;
    }
    int result = LRE_RET_MEMORY_ERROR;
    JSContext *ctx = regexp_host();
    if (ctx) {
        int polls = REGEXP_MATCH_POLLS;
        JS_SetInterruptHandler(JS_GetRuntime(ctx), regexp_give_up, &polls);
        result = lre_exec(capture, pattern->bytecode, characters, (int)start, (int)length, is_8_bit ? 0 : 1, ctx);
        JS_SetInterruptHandler(JS_GetRuntime(ctx), NULL, NULL);
    }
    if (result == 1 && offsets) {
        const uint8_t *base = characters;
        int shift = is_8_bit ? 0 : 1;
        for (int i = 0; i < pattern->captures; i++) {
            const uint8_t *from = capture[2 * i];
            const uint8_t *to = capture[2 * i + 1];
            bool took_part = from && to;
            offsets[2 * i] = took_part ? (uint32_t)((from - base) >> shift) : UINT32_MAX;
            offsets[2 * i + 1] = took_part ? (uint32_t)((to - base) >> shift) : UINT32_MAX;
        }
    }
    if (capture != inline_capture)
        free(capture);
    return result;
}

bool Yarr__RegularExpression__exec(RegexpPattern *pattern, const void *characters, uint32_t length, bool is_8_bit, uint32_t start, uint32_t *offsets)
{
    return regexp_run(pattern, characters, length, is_8_bit, start, offsets) == 1;
}

bool Yarr__RegularExpression__matches(RegexpPattern *pattern, const void *characters, uint32_t length, bool is_8_bit)
{
    return regexp_run(pattern, characters, length, is_8_bit, 0, NULL) == 1;
}

void Yarr__RegularExpression__deinit(RegexpPattern *pattern)
{
    free(pattern);
}
