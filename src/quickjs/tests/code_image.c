//! Compiled code that runtimes share: every runtime reads text and tables out of the same pages, nobody can write into them, and they go with the
//! last one who holds them.
#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <sys/mman.h>
static const void *watched;
static int unmapped;
static bool refuses_pages, refuses_protection;
static void *asked_mmap(void *address, size_t size, int rights, int flags, int file, off_t offset)
{
    if (refuses_pages) {
        errno = ENOMEM;
        return MAP_FAILED;
    }
    return mmap(address, size, rights, flags, file, offset);
}
static int asked_mprotect(void *address, size_t size, int rights)
{
    if (refuses_protection) {
        errno = ENOMEM;
        return -1;
    }
    return mprotect(address, size, rights);
}
static int watched_munmap(void *address, size_t size)
{
    if (watched && address == __atomic_load_n(&watched, __ATOMIC_ACQUIRE))
        __atomic_fetch_add(&unmapped, 1, __ATOMIC_RELAXED);
    return munmap(address, size);
}
#define mmap asked_mmap
#define mprotect asked_mprotect
#define munmap watched_munmap

#include "harness.h"

#include <pthread.h>
#include <signal.h>
#include <sys/wait.h>

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static const char layer[] =
    "(() => { 'use strict';\n"
    "const kept = [];\n"
    "class Point { #x = 1; static made = 0; constructor(a) { this.a = a; Point.made++; } get x() { return this.#x; } sum(b) { return this.a + this.#x + b; } }\n"
    "function thrower(a) {\n"
    "  return a.first.second(  a.third  );\n"
    "}\n"
    "const arrow = (a, b = 'ğüş') => `${a}${b}€`;\n"
    "async function* later(n) { for (let i = 0; i < n; i++) yield i; }\n"
    "globalThis.said = () => {\n"
    "  const out = [];\n"
    "  const tried = f => { try { out.push(String(f())); } catch (e) { out.push(e.name + ': ' + e.message + '\\n' + e.stack); } };\n"
    "  tried(() => thrower({}));\n"
    "  tried(() => thrower({ first: {} }));\n"
    "  tried(() => thrower(null));\n"
    "  tried(() => undefined_name);\n"
    "  tried(() => new kept.nothing(1));\n"
    "  tried(() => new Point(2).sum(3) + Point.made);\n"
    "  tried(() => (0, eval)('(function inner() { return inner.toString() + new Error(1).stack })()'));\n"
    "  tried(() => new Function('a', 'return a.b.c')({}));\n"
    "  tried(() => [3, 1].map(function each(v) { if (v === 1) throw new RangeError('at one'); return v; }));\n"
    "  for (const f of [Point, thrower, arrow, later, Object.getOwnPropertyDescriptor(Point.prototype, 'x').get, globalThis.said])\n"
    "    out.push(f.toString(), f.name, f.length);\n"
    "  return out.join('\\n');\n"
    "};\n"
    "globalThis.work = n => { let t = 0; const p = new Point(1); for (let i = 0; i < n; i++) t += p.sum(i) + p.x; return t; };\n"
    "})();\n"
    "//";

enum { FILLED = 300000, SMALL_RUNTIME = 1 << 20 };

typedef struct Bytes {
    uint8_t *at;
    size_t size;
} Bytes;

typedef struct Guest {
    JSRuntime *rt;
    JSContext *ctx;
} Guest;

static Guest born(const JSMallocFunctions *functions)
{
    Guest guest = { functions ? JS_NewRuntime2(functions, NULL) : JS_NewRuntime(), NULL };
    JS_SetMaxStackSize(guest.rt, 1 << 20);
    guest.ctx = JS_NewContext(guest.rt);
    return guest;
}

static void ends(Guest *guest)
{
    JS_FreeContext(guest->ctx);
    JS_FreeRuntime(guest->rt);
}

/// The layer with a long comment behind it, so that the text outweighs everything else.
static Bytes compiled(int flags, int type)
{
    Guest guest = born(NULL);
    size_t length = sizeof(layer) - 1 + FILLED;
    char *source = malloc(length + 1);
    memset(memcpy(source, layer, sizeof(layer) - 1) + sizeof(layer) - 1, 'x', FILLED);
    source[length] = 0;
    JSValue code = JS_Eval(guest.ctx, source, length, "layer.js", type | JS_EVAL_FLAG_COMPILE_ONLY);
    Bytes bytes;
    uint8_t *written = JS_WriteObject(guest.ctx, &bytes.size, code, JS_WRITE_OBJ_BYTECODE | flags);
    CHECK(written != NULL);
    bytes.at = memcpy(malloc(bytes.size), written, bytes.size);
    js_free(guest.ctx, written);
    JS_FreeValue(guest.ctx, code);
    free(source);
    ends(&guest);
    return bytes;
}

static bool runs(const Guest *guest, JSValue code)
{
    JSValue result = JS_IsException(code) ? code : JS_EvalFunction(guest->ctx, code);
    bool is_right = !JS_IsException(result);
    if (!is_right) {
        JSValue error = JS_GetException(guest->ctx);
        const char *text = JS_ToCString(guest->ctx, error);
        printf("     threw: %s\n", text ? text : "?");
        JS_FreeCString(guest->ctx, text);
        JS_FreeValue(guest->ctx, error);
    }
    JS_FreeValue(guest->ctx, result);
    return is_right;
}

static char *answer(const Guest *guest, const char *source)
{
    JSValue result = JS_Eval(guest->ctx, source, strlen(source), "asks.js", JS_EVAL_TYPE_GLOBAL);
    if (JS_IsException(result))
        result = JS_GetException(guest->ctx);
    const char *text = JS_ToCString(guest->ctx, result);
    char *copy = strdup(text ? text : "no text");
    JS_FreeCString(guest->ctx, text);
    JS_FreeValue(guest->ctx, result);
    return copy;
}

static bool answers(const Guest *guest, const char *source, const char *expected)
{
    char *text = answer(guest, source);
    bool is_right = !strcmp(text, expected);
    if (!is_right) {
        size_t same = 0;
        while (text[same] && text[same] == expected[same])
            same++;
        same -= same < 100 ? same : 100;
        printf("     expected: %.300s\n     found: %.300s\n", expected + same, text + same);
    }
    free(text);
    return is_right;
}

static void watch(const JSCodeImage *image)
{
    watched = image;
    unmapped = 0;
}

static bool lies_in(const JSCodeImage *image, const void *at)
{
    return (const uint8_t *)at >= image->bytes && (const uint8_t *)at < image->bytes + image->size;
}

/// Of all functions that are not the engine's own: how many there are, and how many have a table or a text outside of the image.
static int functions_of(const Guest *guest, const JSCodeImage *image, int *outside)
{
    int count = 0;
    struct list_head *at;
    *outside = 0;
    list_for_each(at, &guest->rt->gc_obj_list) {
        JSGCObjectHeader *header = list_entry(at, JSGCObjectHeader, link);
        const JSFunctionBytecode *code = (JSFunctionBytecode *)header;
        if (JS_GC_TYPE(header) != JS_GC_OBJ_TYPE_FUNCTION_BYTECODE || code->is_builtin || code->parts)
            continue;
        count++;
        *outside += (code->pc2line_buf && !lies_in(image, code->pc2line_buf)) || (code->text && !lies_in(image, code->text->buf))
            || (code->source && !lies_in(image, code->source));
    }
    return count;
}

static bool text_ends_with_zero(const Guest *guest)
{
    struct list_head *at;
    int texts = 0;
    list_for_each(at, &guest->rt->gc_obj_list) {
        JSGCObjectHeader *header = list_entry(at, JSGCObjectHeader, link);
        const JSFunctionBytecode *code = (JSFunctionBytecode *)header;
        if (JS_GC_TYPE(header) != JS_GC_OBJ_TYPE_FUNCTION_BYTECODE || code->is_builtin || code->parts)
            continue;
        if (!code->text || code->text->buf[code->text->len])
            return false;
        texts++;
    }
    return texts;
}

/// Stacks, error texts that name an operand, the text of functions, code that is made while it runs, and the bytes that it is written to again.
static void an_image_says_what_the_bytes_say(void)
{
    static const int flags[] = { 0, JS_WRITE_OBJ_STRIP_SOURCE, JS_WRITE_OBJ_STRIP_DEBUG, JS_WRITE_OBJ_STRIP_SOURCE | JS_WRITE_OBJ_SOURCE_PLACES };
    for (int i = 0; i < countof(flags); i++) {
        for (int read = 0; read <= JS_READ_OBJ_BUILTIN; read += JS_READ_OBJ_BUILTIN) {
            Bytes bytes = compiled(flags[i], JS_EVAL_TYPE_GLOBAL);
            JSCodeImage *image = JS_NewCodeImage(bytes.at, bytes.size);
            Guest own = born(NULL), shares = born(NULL);
            JSValue first = JS_ReadObject(own.ctx, bytes.at, bytes.size, JS_READ_OBJ_BYTECODE | read);
            JSValue second = JS_ReadCodeImage(shares.ctx, image, read);
            int outside;
            if (!read) {
                CHECK(functions_of(&shares, image, &outside) >= 20 && outside == 0);
                CHECK(flags[i] || text_ends_with_zero(&shares));
                CHECK(functions_of(&own, image, &outside) >= 20 && (outside >= 20) == (flags[i] != JS_WRITE_OBJ_STRIP_DEBUG));
            }
            size_t size;
            uint8_t *again = JS_WriteObject(shares.ctx, &size, second, JS_WRITE_OBJ_BYTECODE | (flags[i] & ~JS_WRITE_OBJ_SOURCE_PLACES));
            CHECK(again && ((flags[i] & JS_WRITE_OBJ_SOURCE_PLACES) || (size == bytes.size && !memcmp(again, bytes.at, size))));
            js_free(shares.ctx, again);
            CHECK(runs(&own, first) && runs(&shares, second));
            for (int turn = 0; turn < 2; turn++) {
                char *text = answer(&own, "said()");
                CHECK(strlen(text) > 1000);
                CHECK(flags[i] || read || strstr(text, "layer.js:5:"));
                CHECK(flags[i] || read || strstr(text, "a.first.second"));
                CHECK(answers(&shares, "said()", text));
                free(text);
                CHECK(answers(&own, "work(500)", "126250") && answers(&shares, "work(500)", "126250"));
            }
            ends(&own);
            ends(&shares);
            JS_FreeCodeImage(image);
            free(bytes.at);
        }
    }
}

static void a_module_comes_from_an_image_too(void)
{
    Bytes bytes = compiled(0, JS_EVAL_TYPE_MODULE);
    JSCodeImage *image = JS_NewCodeImage(bytes.at, bytes.size);
    Guest own = born(NULL), shares = born(NULL);
    CHECK(runs(&own, JS_ReadObject(own.ctx, bytes.at, bytes.size, JS_READ_OBJ_BYTECODE)));
    CHECK(runs(&shares, JS_ReadCodeImage(shares.ctx, image, 0)));
    char *text = answer(&own, "said()");
    CHECK(strstr(text, "layer.js:5:") && answers(&shares, "said()", text));
    free(text);
    ends(&own);
    ends(&shares);
    JS_FreeCodeImage(image);
    free(bytes.at);
}

/// The first, a middle and the last byte.
static void a_write_into_an_image_ends_the_process(void)
{
    Bytes bytes = compiled(0, JS_EVAL_TYPE_GLOBAL);
    JSCodeImage *image = JS_NewCodeImage(bytes.at, bytes.size);
    const size_t places[] = { 0, image->size / 2, image->size - 1 };
    for (int i = 0; i < countof(places); i++) {
        fflush(stdout);
        pid_t child = fork();
        if (!child) {
            signal(SIGSEGV, SIG_DFL);
            signal(SIGBUS, SIG_DFL);
            *(volatile uint8_t *)&image->bytes[places[i]] = 0;
            _exit(0);
        }
        int status;
        CHECK(waitpid(child, &status, 0) == child && WIFSIGNALED(status) && (WTERMSIG(status) == SIGSEGV || WTERMSIG(status) == SIGBUS));
    }
    CHECK(!memcmp(image->bytes, bytes.at, bytes.size));
    JS_FreeCodeImage(image);
    free(bytes.at);
}

static void a_runtime_pays_for_its_functions_only(void)
{
    Bytes bytes = compiled(0, JS_EVAL_TYPE_GLOBAL);
    JSCodeImage *image = JS_NewCodeImage(bytes.at, bytes.size);
    Guest own = born(NULL), shares = born(NULL);
    JSMemoryUsage before, after;
    size_t used[2];
    JS_ComputeMemoryUsage(own.rt, &before);
    CHECK(runs(&own, JS_ReadObject(own.ctx, bytes.at, bytes.size, JS_READ_OBJ_BYTECODE)));
    JS_ComputeMemoryUsage(own.rt, &after);
    used[0] = after.malloc_size - before.malloc_size;
    CHECK(after.js_func_size - before.js_func_size > FILLED && after.js_func_pc2line_size > before.js_func_pc2line_size);
    JS_ComputeMemoryUsage(shares.rt, &before);
    CHECK(runs(&shares, JS_ReadCodeImage(shares.ctx, image, 0)));
    JS_ComputeMemoryUsage(shares.rt, &after);
    used[1] = after.malloc_size - before.malloc_size;
    CHECK(used[0] > used[1] + FILLED);
    CHECK(after.js_func_size - before.js_func_size < FILLED / 10 && after.js_func_pc2line_size == before.js_func_pc2line_size);
    ends(&own);
    ends(&shares);

    own = born(NULL), shares = born(NULL);
    JS_SetMemoryLimit(own.rt, SMALL_RUNTIME / 4);
    JS_SetMemoryLimit(shares.rt, SMALL_RUNTIME / 4);
    JSValue refused = JS_ReadObject(own.ctx, bytes.at, bytes.size, JS_READ_OBJ_BYTECODE);
    CHECK(JS_IsException(refused));
    JS_FreeValue(own.ctx, JS_GetException(own.ctx));
    CHECK(runs(&shares, JS_ReadCodeImage(shares.ctx, image, 0)));
    CHECK(answers(&shares, "work(5)", "25"));
    ends(&own);
    ends(&shares);
    JS_FreeCodeImage(image);
    free(bytes.at);
}

static void an_image_goes_with_the_last_who_holds_it(void)
{
    Bytes bytes = compiled(0, JS_EVAL_TYPE_GLOBAL);
    JSCodeImage *image = JS_NewCodeImage(bytes.at, bytes.size);
    watch(image);
    JS_FreeCodeImage(image);
    CHECK(unmapped == 1);
    JS_FreeCodeImage(NULL);

    image = JS_NewCodeImage(bytes.at, bytes.size);
    watch(image);
    Guest first = born(NULL), second = born(NULL);
    CHECK(runs(&first, JS_ReadCodeImage(first.ctx, image, 0)));
    JS_FreeValue(first.ctx, JS_ReadCodeImage(first.ctx, image, 0));
    CHECK(first.rt->image_count == 1 && image->uses == 2);
    JSContext *another = JS_NewContext(second.rt);
    CHECK(runs(&second, JS_ReadCodeImage(second.ctx, image, 0)));
    JS_FreeValue(another, JS_ReadCodeImage(another, image, 0));
    JS_FreeContext(another);
    CHECK(second.rt->image_count == 1 && image->uses == 3);
    JS_FreeCodeImage(image);
    ends(&first);
    CHECK(unmapped == 0 && image->uses == 1);
    char *text = answer(&second, "said()");
    CHECK(strstr(text, "layer.js:5:"));
    free(text);
    free(answer(&second, "delete globalThis.said; delete globalThis.work"));
    JS_RunGC(second.rt);
    CHECK(unmapped == 0);
    ends(&second);
    CHECK(unmapped == 1);
    free(bytes.at);
}

static void a_system_without_pages_gives_no_image(void)
{
    uint8_t byte = 0;
    refuses_pages = true;
    CHECK(JS_NewCodeImage(&byte, 1) == NULL);
    refuses_pages = false;
    refuses_protection = true;
    CHECK(JS_NewCodeImage(&byte, 1) == NULL);
    refuses_protection = false;
    CHECK(JS_NewCodeImage(&byte, SIZE_MAX - 1) == NULL);
}

static long requests, failing;

static bool is_refused(void)
{
    return ++requests == failing;
}

static void *poor_calloc(void *opaque, size_t count, size_t size) { return is_refused() ? NULL : calloc(count, size); }
static void *poor_malloc(void *opaque, size_t size) { return is_refused() ? NULL : malloc(size); }
static void poor_free(void *opaque, void *p) { free(p); }
static void *poor_realloc(void *opaque, void *p, size_t size) { return is_refused() ? NULL : realloc(p, size); }

/// Every request for memory fails once while an image is read. The runtime goes on, can read the image again, and leaves nothing behind.
static void each_request_for_memory_can_fail(void)
{
    static const JSMallocFunctions poor = { poor_calloc, poor_malloc, poor_free, poor_realloc, js__malloc_usable_size };
    Bytes bytes = compiled(0, JS_EVAL_TYPE_GLOBAL);
    JSCodeImage *image = JS_NewCodeImage(bytes.at, bytes.size);
    watch(image);
    bool has_failed = true;
    int failures_seen = 0;
    for (long at = 1; has_failed && at < 5000; at++) {
        failing = 0;
        Guest guest = born(&poor);
        requests = 0;
        failing = at;
        JSValue code = JS_ReadCodeImage(guest.ctx, image, 0);
        has_failed = requests >= at;
        failing = 0;
        failures_seen += JS_IsException(code);
        if (JS_IsException(code))
            JS_FreeValue(guest.ctx, JS_GetException(guest.ctx));
        else
            JS_FreeValue(guest.ctx, code);
        CHECK(image->uses == 1u + guest.rt->image_count);
        if (at % 8 == 1)
            CHECK(runs(&guest, JS_ReadCodeImage(guest.ctx, image, 0)) && answers(&guest, "work(5)", "25"));
        ends(&guest);
        CHECK(image->uses == 1);
    }
    CHECK(!has_failed && failures_seen > 3);
    CHECK(unmapped == 0);
    JS_FreeCodeImage(image);
    CHECK(unmapped == 1);
    free(bytes.at);
}

/// The checksum is switched off. The length of a table has 31 bits in the head of a function.
static void a_length_that_does_not_fit_is_refused(void)
{
    static const uint8_t huge[] = { 0x80, 0x80, 0x80, 0x80, 0x08 };
    JSValue code = JS_Eval(ctx, "1", 1, "one.js", JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY);
    const JSFunctionBytecode *function = JS_VALUE_GET_PTR(code);
    size_t size, tail = js_pc2line_len(function) + 2;
    uint8_t *bytes = JS_WriteObject(ctx, &size, code, JS_WRITE_OBJ_BYTECODE | JS_WRITE_OBJ_STRIP_SOURCE);
    CHECK(js_pc2line_len(function) < 128 && bytes[size - tail] == js_pc2line_len(function) && bytes[size - tail + 1] == 0);
    uint8_t changed[256];
    CHECK(size < 200);
    memcpy(changed, bytes, size - tail);
    memcpy(changed + size - tail, huge, sizeof(huge));
    changed[size - tail + sizeof(huge)] = 0;
    memset(changed + 1, 0xff, 4);
    JSValue read = JS_ReadObject(ctx, changed, size - tail + sizeof(huge) + 1, JS_READ_OBJ_BYTECODE);
    CHECK(JS_IsException(read));
    JS_FreeValue(ctx, JS_GetException(ctx));
    js_free(ctx, bytes);
    JS_FreeValue(ctx, code);
}

/// The checksum is switched off, so that the reader itself has to find the end.
static void an_image_that_is_cut_off_is_refused(void)
{
    Bytes bytes = compiled(0, JS_EVAL_TYPE_GLOBAL);
    memset(bytes.at + 1, 0xff, 4);
    size_t ends = bytes.size - 200, step = bytes.size / 300;
    for (size_t size = 1; size < bytes.size; size = size < 200 || size >= ends ? size + 1 : size + step < ends ? size + step : ends) {
        JSCodeImage *image = JS_NewCodeImage(bytes.at, size);
        JSValue code = JS_ReadCodeImage(ctx, image, 0);
        CHECK(JS_IsException(code));
        JS_FreeValue(ctx, JS_GetException(ctx));
        JS_FreeCodeImage(image);
    }
    free(bytes.at);
}

#ifdef FORCE_GC_AT_MALLOC
enum { THREADS = 8, LIVES = 2 };
#else
enum { THREADS = 8, LIVES = 6 };
#endif

/// The barrier of pthread is not on macOS.
typedef struct Gate {
    pthread_mutex_t lock;
    pthread_cond_t opens;
    int missing;
} Gate;

typedef struct Crowd {
    JSCodeImage *image;
    const char *text;
    Gate begins, has_read;
} Crowd;

static Gate gate_for(int count)
{
    return (Gate){ PTHREAD_MUTEX_INITIALIZER, PTHREAD_COND_INITIALIZER, count };
}

static void meet(Gate *gate)
{
    pthread_mutex_lock(&gate->lock);
    if (--gate->missing == 0)
        pthread_cond_broadcast(&gate->opens);
    while (gate->missing > 0)
        pthread_cond_wait(&gate->opens, &gate->lock);
    pthread_mutex_unlock(&gate->lock);
}

static void *lives(void *argument)
{
    Crowd *crowd = argument;
    bool is_right = true;
    meet(&crowd->begins);
    for (int life = 0; life < LIVES; life++) {
        Guest guest = born(NULL);
        is_right &= runs(&guest, JS_ReadCodeImage(guest.ctx, crowd->image, 0));
        if (life == LIVES - 1)
            meet(&crowd->has_read);
        is_right &= answers(&guest, "work(300)", "45750") && answers(&guest, "said()", crowd->text) && answers(&guest, "work(300)", "45750");
        ends(&guest);
    }
    return is_right ? NULL : crowd;
}

/// The host lets go while all of them still run its code, so the last thread frees the pages.
static void threads_read_and_free_at_the_same_time(void)
{
    Bytes bytes = compiled(0, JS_EVAL_TYPE_GLOBAL);
    Guest own = born(NULL);
    CHECK(runs(&own, JS_ReadObject(own.ctx, bytes.at, bytes.size, JS_READ_OBJ_BYTECODE)));
    CHECK(answers(&own, "work(300)", "45750"));
    char *text = answer(&own, "said()");
    ends(&own);
    Crowd crowd = { JS_NewCodeImage(bytes.at, bytes.size), text, gate_for(THREADS), gate_for(THREADS + 1) };
    watch(crowd.image);
    pthread_t threads[THREADS];
    for (int i = 0; i < THREADS; i++)
        CHECK(!pthread_create(&threads[i], NULL, lives, &crowd));
    meet(&crowd.has_read);
    JS_FreeCodeImage(crowd.image);
    for (int i = 0; i < THREADS; i++) {
        void *wrong;
        CHECK(!pthread_join(threads[i], &wrong) && !wrong);
    }
    CHECK(unmapped == 1);
    free(text);
    free(bytes.at);
}

int main(void)
{
    static const LkTest tests[] = {
        { "an image says what the bytes say", an_image_says_what_the_bytes_say },
        { "a module comes from an image too", a_module_comes_from_an_image_too },
        { "a write into an image ends the process", a_write_into_an_image_ends_the_process },
        { "a runtime pays for its functions only", a_runtime_pays_for_its_functions_only },
        { "an image goes with the last who holds it", an_image_goes_with_the_last_who_holds_it },
        { "a system without pages gives no image", a_system_without_pages_gives_no_image },
        { "each request for memory can fail", each_request_for_memory_can_fail },
        { "an image that is cut off is refused", an_image_that_is_cut_off_is_refused },
        { "a length that does not fit is refused", a_length_that_does_not_fit_is_refused },
        { "threads read and free at the same time", threads_read_and_free_at_the_same_time },
    };
    return run_tests(tests, countof(tests), NULL);
}
