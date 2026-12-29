//! Compiled code that runtimes share: every runtime reads text and tables out of the same pages, nobody can write into them, and they go with the
//! last one who holds them.
#include <errno.h>
#include <stdbool.h>
#include <stddef.h>
#include <sys/mman.h>
static const void *watched;
static int unmapped;
static size_t mapped_size, unmapped_size;
static bool refuses_pages, refuses_protection;
static void *asked_mmap(void *address, size_t size, int rights, int flags, int file, off_t offset)
{
    if (refuses_pages) {
        errno = ENOMEM;
        return MAP_FAILED;
    }
    __atomic_store_n(&mapped_size, size, __ATOMIC_RELAXED);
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
    if (watched && address == __atomic_load_n(&watched, __ATOMIC_ACQUIRE)) {
        __atomic_store_n(&unmapped_size, size, __ATOMIC_RELAXED);
        __atomic_fetch_add(&unmapped, 1, __ATOMIC_RELAXED);
    }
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

static Bytes compiled_text(const char *source, size_t length, int flags, int type)
{
    Guest guest = born(NULL);
    JSValue code = JS_Eval(guest.ctx, source, length, "layer.js", type | JS_EVAL_FLAG_COMPILE_ONLY);
    Bytes bytes;
    uint8_t *written = JS_WriteObject(guest.ctx, &bytes.size, code, JS_WRITE_OBJ_BYTECODE | flags);
    CHECK(written != NULL);
    bytes.at = memcpy(malloc(bytes.size), written, bytes.size);
    js_free(guest.ctx, written);
    JS_FreeValue(guest.ctx, code);
    ends(&guest);
    return bytes;
}

/// The layer with a long comment behind it, so that the text outweighs everything else.
static Bytes compiled(int flags, int type)
{
    size_t length = sizeof(layer) - 1 + FILLED;
    char *source = malloc(length + 1);
    memset(memcpy(source, layer, sizeof(layer) - 1) + sizeof(layer) - 1, 'x', FILLED);
    source[length] = 0;
    Bytes bytes = compiled_text(source, length, flags, type);
    free(source);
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

static int unread_functions(const Guest *guest)
{
    int count = 0;
    struct list_head *at;
    list_for_each(at, &guest->rt->gc_obj_list) {
        JSGCObjectHeader *header = list_entry(at, JSGCObjectHeader, link);
        count += JS_GC_TYPE(header) == JS_GC_OBJ_TYPE_FUNCTION_BYTECODE && js_is_unread((JSFunctionBytecode *)header);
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
    static const int flags[] = { 0, JS_WRITE_OBJ_STRIP_SOURCE, JS_WRITE_OBJ_STRIP_DEBUG, JS_WRITE_OBJ_STRIP_SOURCE | JS_WRITE_OBJ_SOURCE_PLACES,
        JS_WRITE_OBJ_IMAGE, JS_WRITE_OBJ_IMAGE | JS_WRITE_OBJ_STRIP_SOURCE, JS_WRITE_OBJ_IMAGE | JS_WRITE_OBJ_STRIP_DEBUG,
        JS_WRITE_OBJ_IMAGE | JS_WRITE_OBJ_STRIP_SOURCE | JS_WRITE_OBJ_SOURCE_PLACES };
    for (int i = 0; i < countof(flags); i++) {
        for (int read = 0; read <= JS_READ_OBJ_BUILTIN; read += JS_READ_OBJ_BUILTIN) {
            Bytes bytes = compiled(flags[i], JS_EVAL_TYPE_GLOBAL);
            JSCodeImage *image = JS_NewCodeImage(bytes.at, bytes.size);
            Guest own = born(NULL), shares = born(NULL);
            JSValue first = JS_ReadObject(own.ctx, bytes.at, bytes.size, JS_READ_OBJ_BYTECODE | read);
            JSValue second = JS_ReadCodeImage(shares.ctx, image, read);
            const int strips = flags[i] & ~JS_WRITE_OBJ_IMAGE;
            int outside;
            if (!read) {
                const int there = functions_of(&shares, image, &outside);
                CHECK(outside == 0 && (flags[i] & JS_WRITE_OBJ_IMAGE ? there == 2 && unread_functions(&shares) == 1 : there >= 20 && unread_functions(&shares) == 0));
                CHECK(strips || text_ends_with_zero(&shares));
                CHECK(functions_of(&own, image, &outside) >= 20 && (outside >= 20) == (strips != JS_WRITE_OBJ_STRIP_DEBUG));
            }
            size_t size;
            uint8_t *again = JS_WriteObject(shares.ctx, &size, second, JS_WRITE_OBJ_BYTECODE | (flags[i] & ~JS_WRITE_OBJ_SOURCE_PLACES));
            CHECK(again && ((flags[i] & JS_WRITE_OBJ_SOURCE_PLACES) || (size == bytes.size && !memcmp(again, bytes.at, size))));
            js_free(shares.ctx, again);
            CHECK(unread_functions(&shares) == 0);
            if (i % 2) {
                JS_FreeValue(shares.ctx, second);
                second = JS_ReadCodeImage(shares.ctx, image, read);
            }
            CHECK(runs(&own, first) && runs(&shares, second));
            for (int turn = 0; turn < 2; turn++) {
                char *text = answer(&own, "said()");
                CHECK(strlen(text) > 1000);
                CHECK(strips || read || strstr(text, "layer.js:5:"));
                CHECK(strips || read || strstr(text, "a.first.second"));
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

static void a_module_comes_from_an_image_too_with(int flags)
{
    Bytes bytes = compiled(flags, JS_EVAL_TYPE_MODULE);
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

static void a_module_comes_from_an_image_too(void)
{
    a_module_comes_from_an_image_too_with(0);
    a_module_comes_from_an_image_too_with(JS_WRITE_OBJ_IMAGE);
}

/// The first, a middle and the last byte, and the last place of a name, for which there are more names than fit into a page.
static void a_write_into_an_image_ends_the_process(void)
{
    enum { NAMES = 5000 };
    char *text = malloc(NAMES * 8 + 1), *end = text;
    for (int i = 0; i < NAMES; i++)
        end += sprintf(end, "_%d;", i);
    Bytes bytes = compiled_text(text, end - text, 0, JS_EVAL_TYPE_GLOBAL);
    free(text);
    JSCodeImage *image = JS_NewCodeImage(bytes.at, bytes.size);
    CHECK(image->names && image->name_count >= NAMES);
    const size_t places[] = { 0, image->size / 2, image->size - 1, (const uint8_t *)&image->names[image->name_count - 1] - image->bytes };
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

static void an_image_goes_with_the_last_who_holds_it_with(int flags)
{
    Bytes bytes = compiled(flags, JS_EVAL_TYPE_GLOBAL);
    JSCodeImage *image = JS_NewCodeImage(bytes.at, bytes.size);
    size_t whole = mapped_size;
    watch(image);
    JS_FreeCodeImage(image);
    CHECK(unmapped == 1 && unmapped_size == whole && whole > bytes.size);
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

static void an_image_goes_with_the_last_who_holds_it(void)
{
    an_image_goes_with_the_last_who_holds_it_with(0);
    an_image_goes_with_the_last_who_holds_it_with(JS_WRITE_OBJ_IMAGE);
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
/// If it is set, only the requests until its body has been read count.
static const JSFunctionBytecode *in_question;

static bool is_refused(void)
{
    return (!in_question || js_is_unread(in_question)) && ++requests == failing;
}

static void *poor_calloc(void *opaque, size_t count, size_t size) { return is_refused() ? NULL : calloc(count, size); }
static void *poor_malloc(void *opaque, size_t size) { return is_refused() ? NULL : malloc(size); }
static void poor_free(void *opaque, void *p) { free(p); }
static void *poor_realloc(void *opaque, void *p, size_t size) { return is_refused() ? NULL : realloc(p, size); }

/// Every request for memory fails once while an image is read. The runtime goes on, can read the image again, and leaves nothing behind.
static void each_request_for_memory_can_fail_with(int flags)
{
    static const JSMallocFunctions poor = { poor_calloc, poor_malloc, poor_free, poor_realloc, js__malloc_usable_size };
    Bytes bytes = compiled(flags, JS_EVAL_TYPE_GLOBAL);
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
    CHECK(!has_failed && (failures_seen > 3 || (flags && !JS_ARENA_LARGE_BLOCKS_ONLY)));
    CHECK(unmapped == 0);
    JS_FreeCodeImage(image);
    CHECK(unmapped == 1);
    free(bytes.at);
}

static void each_request_for_memory_can_fail(void)
{
    each_request_for_memory_can_fail_with(0);
    each_request_for_memory_can_fail_with(JS_WRITE_OBJ_IMAGE);
}

/// The checksum is switched off. The length of a table has 31 bits in the head of a function, in which this one would be the zero that can be read.
static void a_length_that_does_not_fit_is_refused(void)
{
    static const uint8_t huge[] = { 0x80, 0x80, 0x80, 0x80, 0x08 };
    JSValue code = JS_Eval(ctx, "1", 1, "one.js", JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY);
    const JSFunctionBytecode *function = JS_VALUE_GET_PTR(code);
    const int length = js_pc2line_len(function);
    size_t size, front = 0;
    uint8_t *bytes = JS_WriteObject(ctx, &size, code, JS_WRITE_OBJ_BYTECODE | JS_WRITE_OBJ_STRIP_SOURCE);
    while (front + 2 + length < size && (bytes[front] != length || bytes[front + 1] || memcmp(&bytes[front + 2], function->pc2line_buf, length)))
        front++;
    CHECK(length > 0 && length < 128 && front + 2 + length < size);
    uint8_t changed[256];
    CHECK(size < 200);
    for (int is_huge = 0; is_huge < 2; is_huge++) {
        const uint8_t none = 0, *said = is_huge ? huge : &none;
        size_t end = front, rest = front + 2 + length;
        memcpy(changed, bytes, front);
        memcpy(changed + end, said, is_huge ? sizeof(huge) : 1);
        end += is_huge ? sizeof(huge) : 1;
        changed[end++] = 0;
        memcpy(changed + end, bytes + rest, size - rest);
        memset(changed + 1, 0xff, 4);
        JSValue read = JS_ReadObject(ctx, changed, end + size - rest, JS_READ_OBJ_BYTECODE);
        CHECK(JS_IsException(read) == is_huge);
        JS_FreeValue(ctx, read);
        JS_FreeValue(ctx, JS_GetException(ctx));
    }
    js_free(ctx, bytes);
    JS_FreeValue(ctx, code);
}

/// The checksum is switched off, so that the reader itself has to find the end.
static void an_image_that_is_cut_off_is_refused_with(int flags)
{
    Bytes bytes = compiled(flags, JS_EVAL_TYPE_GLOBAL);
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

static void an_image_that_is_cut_off_is_refused(void)
{
    an_image_that_is_cut_off_is_refused_with(0);
    an_image_that_is_cut_off_is_refused_with(JS_WRITE_OBJ_IMAGE);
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
static void threads_read_and_free_at_the_same_time_with(int flags)
{
    Bytes bytes = compiled(flags, JS_EVAL_TYPE_GLOBAL);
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

static void threads_read_and_free_at_the_same_time(void)
{
    threads_read_and_free_at_the_same_time_with(0);
    threads_read_and_free_at_the_same_time_with(JS_WRITE_OBJ_IMAGE);
}

/// Functions of every kind. `kinds` holds how each is called and what it gives.
static const char kinds[] =
    "(() => { 'use strict';\n"
    "const factor = 7; let seen = 0;\n"
    "const tag = (strings, ...values) => strings.raw.join('|') + values.join();\n"
    "class Base { constructor(a) { this.a = a; } twice() { return this.a * 2; } }\n"
    "const loose = new Function('return (function (a) { arguments[0] = 9; return a; })')();\n"
    "globalThis.kinds = {\n"
    "  plain: [function plain(a, b = 2, ...c) { return a + b + c.length; }, f => f(1, undefined, 5, 5), '5'],\n"
    "  arrow: [(x, y) => x * factor + y, f => f(2, 1), '15'],\n"
    "  writes: [() => { seen += factor; return seen; }, f => f() - seen + factor, '7'],\n"
    "  generator: [function* (n) { let last = 0; for (let i = 0; i < n; i++) last = yield i + factor + (last ?? 0); }, f => { const g = f(3), h = f(1); return [...g, ...h].join(); }, '7,8,9,7'],\n"
    "  begun: [function* (a = factor) { yield a; yield () => a; }, f => { const g = f(), h = f(3); return [h.next().value, g.next().value, h.next().value()].join(); }, '3,7,3'],\n"
    "  later: [async (n) => { await 0; return n + factor; }, f => f(1).then(v => { kinds.told = v; }) && 'told', 'told'],\n"
    "  stream: [async function* (n) { yield n; yield n + factor; }, f => (async () => { let t = 0; for await (const v of f(4)) t += v; kinds.streamed = t; })() && 'told', 'told'],\n"
    "  made: [class Made extends Base { static kept = factor; #own = 3; field = factor + 1; static { this.block = 'b'; } constructor(a) { super(a); } get own() { return this.#own; } static #hidden() { return 4; } static asks() { return Made.#hidden(); } twice() { return super.twice() + 1; } },\n"
    "    f => { const m = new f(5); return [m.a, m.own, m.field, m.twice(), f.kept, f.block, f.asks()].join(); }, '5,3,8,11,7,b,4'],\n"
    "  plainClass: [class { }, f => typeof new f(), 'object'],\n"
    "  evaluates: [function (n) { const local = n; return eval('local + factor + new.target'); }, f => f('a'), 'a7undefined'],\n"
    "  tagged: [() => tag`one${1}tw\\o${factor}`, f => f(), 'one|tw\\\\o|1,7'],\n"
    "  sameTexts: [() => { const give = () => (s => s)`x`; return give() === give(); }, f => f(), 'true'],\n"
    "  constants: [() => [123456789012345678901234567890n, 1.5, /a(b)c/gi.exec('xABC')[1], 'ğüş€', 'latin é', { a: 1, 'b-c': [2] }['b-c'][0], Symbol.iterator in []].join(), f => f(), '123456789012345678901234567890,1.5,B,ğüş€,latin é,2,true'],\n"
    "  wide: [() => Object.keys({ '\\x01': 1, 'ā': 2 }).length, f => f(), '2'],\n"
    "  calls: [function calls(n) { return n ? calls(n - 1) + 1 : 0; }, f => f(8), '8'],\n"
    "  throws: [() => { throw new TypeError('own'); }, f => { try { f(); } catch (e) { return e.message + (e instanceof TypeError); } }, 'owntrue'],\n"
    "  nested: [a => b => c => [a, b, c, factor, seen > -1].join(), f => f(1)(2)(3), '1,2,3,7,true'],\n"
    "  accessor: [Object.getOwnPropertyDescriptor({ get x() { return factor; } }, 'x').get, f => f(), '7'],\n"
    "  binds: [function (a, b) { return this + a + b; }, f => f.bind('t', 1)(2), 't12'],\n"
    "  method: [{ m(a) { return super.toString === Object.prototype.toString && a; } }.m, f => f(6), '6'],\n"
    "};\n"
    "globalThis.makes = (a, ...b) => { let c = a, d = b; const e = () => [a, b.length, c, d.length, factor, seen > -1]; return () => { c++; return [a, b.length, c, d.length, factor, e().join('')].join(); }; };\n"
    "globalThis.spins = () => { for (;;); };\n"
    "globalThis.realm = () => (s => s)`x`;\n"
    "globalThis.rarely = (f, n) => { let t = 0; for (let i = 0; i < n; i++) t += i === n - 1 ? f(i) : i; return t; };\n"
    "globalThis.maps = (list, f) => list.map(v => f(v) + 1).join();\n"
    "})()";

static Guest with_kinds(const JSMallocFunctions *functions)
{
    static Bytes bytes;
    if (!bytes.at)
        bytes = compiled_text(kinds, sizeof(kinds) - 1, JS_WRITE_OBJ_IMAGE, JS_EVAL_TYPE_GLOBAL);
    Guest guest = born(functions);
    JSCodeImage *image = JS_NewCodeImage(bytes.at, bytes.size);
    CHECK(runs(&guest, JS_ReadCodeImage(guest.ctx, image, 0)));
    JS_FreeCodeImage(image);
    return guest;
}

/// The code of the function that an expression gives. The caller knows that something else holds it.
static JSFunctionBytecode *code_of(const Guest *guest, const char *source)
{
    JSValue function = JS_Eval(guest->ctx, source, strlen(source), "asks.js", JS_EVAL_TYPE_GLOBAL);
    JSFunctionBytecode *code = JS_GetFunctionBytecode(function);
    CHECK(code != NULL);
    JS_FreeValue(guest->ctx, function);
    return code;
}

static bool all_jobs_run(const Guest *guest)
{
    JSContext *next;
    int left;
    while ((left = JS_ExecutePendingJob(guest->rt, &next)) > 0)
        continue;
    return left == 0;
}

/// Its name, length and text, whether it can construct, and copies of it: nothing of that reads a function. A call does.
static void a_function_is_read_when_it_is_called(void)
{
    static const char *const looks[] = {
        "JSON.stringify(Object.values(kinds).map(k => [k[0].name, k[0].length, k[0].toString(), 'prototype' in k[0], Object.prototype.toString.call(k[0])]))",
        "Object.values(kinds).map(k => { const b = k[0].bind(1); return [b.name, b.length, typeof b, Object.getOwnPropertyNames(k[0]).join()]; }).join()",
    };
    Guest own = born(NULL), shares = with_kinds(NULL);
    CHECK(answers(&own, kinds, "undefined"));
    char *names = answer(&shares, "Object.keys(kinds).join()"), *rest = names;
    CHECK(unread_functions(&shares) > 30);
    for (int i = 0; i < countof(looks); i++) {
        char *text = answer(&own, looks[i]);
        CHECK(strlen(text) > 300 && answers(&shares, looks[i], text));
        free(text);
    }
    JS_RunGC(shares.rt);
    for (const char *name; (name = strsep(&rest, ","));) {
        char source[200], expected[200];
        snprintf(source, sizeof(source), "kinds.%s[0]", name);
        const JSFunctionBytecode *code = code_of(&shares, source);
        CHECK(js_is_unread(code) && !code->vardefs && !code->closure_var && !code->cpool_count && !code->t2);
        snprintf(source, sizeof(source), "kinds.%s[2]", name);
        char *text = answer(&own, source);
        snprintf(expected, sizeof(expected), "%s", text);
        free(text);
        snprintf(source, sizeof(source), "String(kinds.%s[1](kinds.%s[0]))", name, name);
        for (int turn = 0; turn < 3; turn++) {
            bool is_right = answers(&own, source, expected) && answers(&shares, source, expected);
            if (!is_right)
                printf("     %s\n", source);
            CHECK(is_right && !js_is_unread(code));
        }
    }
    CHECK(all_jobs_run(&shares) && answers(&shares, "kinds.told + ',' + kinds.streamed", "8,15"));
    free(names);
    ends(&own);
    ends(&shares);
}

/// A closure needs to know its variables before anybody has read their names.
static void closures_are_made_of_unread_functions(void)
{
    Guest guest = with_kinds(NULL);
    CHECK(answers(&guest, "globalThis.list = []; for (let i = 0; i < 100; i++) list.push(makes(i, i, i)); list.length", "100"));
    const JSFunctionBytecode *code = code_of(&guest, "list[0]");
    CHECK(js_is_unread(code) && code->closure_var_count >= 5);
    JS_RunGC(guest.rt);
    CHECK(answers(&guest, "[list[4](), list[4](), list[9]()].join(';')", "4,2,5,2,7,42527true;4,2,6,2,7,42627true;9,2,10,2,7,921027true"));
    CHECK(!js_is_unread(code));
    CHECK(answers(&guest, "makes('a')()", "a,0,NaN,0,7,a0NaN07true"));
    ends(&guest);
}

/// The realm of a function is where its code was read, whoever calls it first.
static void a_runtime_has_two_contexts(void)
{
    Bytes bytes = compiled_text(kinds, sizeof(kinds) - 1, JS_WRITE_OBJ_IMAGE, JS_EVAL_TYPE_GLOBAL);
    JSCodeImage *image = JS_NewCodeImage(bytes.at, bytes.size);
    Guest first = born(NULL), second = { first.rt, JS_NewContext(first.rt) };
    CHECK(runs(&first, JS_ReadCodeImage(first.ctx, image, 0)) && runs(&second, JS_ReadCodeImage(second.ctx, image, 0)));
    CHECK(first.rt->image_count == 1 && image->uses == 2);
    JS_FreeCodeImage(image);
    JSValue global = JS_GetGlobalObject(second.ctx), theirs = JS_GetGlobalObject(first.ctx);
    JS_SetPropertyStr(second.ctx, global, "theirs", theirs);
    JS_FreeValue(second.ctx, global);
    const JSFunctionBytecode *code = code_of(&first, "realm"), *other = code_of(&second, "realm");
    CHECK(code != other && js_is_unread(code) && js_is_unread(other));
    CHECK(answers(&second, "const given = theirs.realm(); [given instanceof Array, given instanceof theirs.Array, given === theirs.realm()].join()", "false,true,true"));
    CHECK(!js_is_unread(code) && js_is_unread(other));
    CHECK(answers(&second, "[realm() instanceof Array, realm() === theirs.realm()].join()", "true,false"));
    CHECK(answers(&second, "theirs.makes(1, 2)() + makes(3)()", "1,1,2,1,7,11217true3,0,4,0,7,30407true"));
    JS_FreeContext(first.ctx);
    CHECK(answers(&second, "theirs.kinds.tagged[1](theirs.kinds.tagged[0]) + theirs.kinds.nested[0](1)(2)(3)", "one|tw\\o|1,71,2,3,7,true"));
    JS_FreeContext(second.ctx);
    JS_FreeRuntime(first.rt);
    free(bytes.at);
}

/// The call stands in a loop that is machine code by then, and has met another function in each round before.
static void machine_code_calls_an_unread_function(void)
{
    Guest guest = with_kinds(NULL);
    JSFunctionBytecode *code = code_of(&guest, "kinds.arrow[0]");
    CHECK(answers(&guest, "rarely(i => i, 3000) + rarely(i => i, 3000)", "8997000"));
    CHECK(!T2_IS_BUILT || code_of(&guest, "rarely")->t2);
    CHECK(js_is_unread(code) && answers(&guest, "String(rarely(kinds.arrow[0], 3000))", "NaN") && !js_is_unread(code));
    CHECK(!T2_IS_BUILT || t2_calls_before != 1 || code->t2);
    CHECK(answers(&guest, "maps([1, 2, 3], kinds.calls[0])", "2,3,4"));
    CHECK(answers(&guest, "let t = 0; for (let i = 0; i < 5000; i++) t += kinds.arrow[0](i, 1); t", "87487500"));
    CHECK(!T2_IS_BUILT || code->t2);
    ends(&guest);
}

/// Which image a body lies in is asked at the first call.
static void a_runtime_has_two_images(void)
{
    Bytes bytes = compiled(JS_WRITE_OBJ_IMAGE, JS_EVAL_TYPE_GLOBAL);
    JSCodeImage *image = JS_NewCodeImage(bytes.at, bytes.size);
    for (int turn = 0; turn < 2; turn++) {
        Guest guest = with_kinds(NULL);
        CHECK(runs(&guest, JS_ReadCodeImage(guest.ctx, image, turn ? JS_READ_OBJ_BUILTIN : 0)) && guest.rt->image_count == 2);
        CHECK(answers(&guest, "work(5) + kinds.nested[0](1)(2)(3)", "251,2,3,7,true"));
        CHECK(answers(&guest, "kinds.constants[1](kinds.constants[0]) === kinds.constants[2]", "true"));
        ends(&guest);
    }
    JS_FreeCodeImage(image);
    free(bytes.at);
}

/// The first instruction that can run a script stands in front of every one that writes down where the frame is. The stack that this script sees is the
/// one of a function that was read at once, also in the first call. Machine code always writes the place down, so nothing is translated here before its
/// fortieth call, as outside of the tests.
static void a_first_instruction_sees_the_right_stack(void)
{
    static const char source[] =
        "(() => {\n"
        "const seen = [], P = new Proxy(function () {}, { get(t, k) { if (k === 'prototype') seen.push(new Error('here').stack); return Reflect.get(t, k); } });\n"
        "function make(a) {\n  const C = class extends a {};\n  let n = 0;\n  for (const x of [1, 2]) {\n    n += x.valueOf();\n  }\n\n  return n.toString() + C.name;\n}\n"
        "function* gives(a, b = class extends a {}) {\n  let n = 0;\n  for (const x of [1, 2]) {\n    n += x.valueOf();\n  }\n  yield n.toString() + typeof b;\n}\n"
        "async function later(a) {\n  const C = class extends a {};\n  let n = 0;\n  for (const x of [1, 2]) {\n    n += x.valueOf();\n  }\n  return n.toString() + C.name;\n}\n"
        "globalThis.stacks = which => { seen.length = 0; const f = { make, gives, later }[which]; f(P); f(P); return seen.join('---'); };\n"
        "})()";
#ifdef LOKMA_JIT
    const uint32_t before = t2_calls_before;
    t2_calls_before = 40;
#endif
    static const char *const asks[] = { "stacks('make')", "stacks('gives')", "stacks('later')" };
    Bytes bytes = compiled_text(source, sizeof(source) - 1, JS_WRITE_OBJ_IMAGE, JS_EVAL_TYPE_GLOBAL);
    JSCodeImage *image = JS_NewCodeImage(bytes.at, bytes.size);
    Guest own = born(NULL), shares = born(NULL);
    CHECK(runs(&own, JS_ReadObject(own.ctx, bytes.at, bytes.size, JS_READ_OBJ_BYTECODE)) && runs(&shares, JS_ReadCodeImage(shares.ctx, image, 0)));
    CHECK(unread_functions(&shares) >= 4);
    for (int i = 0; i < countof(asks); i++) {
        char *text = answer(&own, asks[i]);
        CHECK(strstr(text, "---") && strstr(text, "layer.js"));
        CHECK(answers(&shares, asks[i], text));
        free(text);
    }
    ends(&own);
    ends(&shares);
    JS_FreeCodeImage(image);
    free(bytes.at);
#ifdef LOKMA_JIT
    t2_calls_before = before;
#endif
}

static int stops_after;

static int stops(JSContext *asks, void *opaque)
{
    return --stops_after <= 0;
}

/// A limit of time that is over at the first call, and one that ends inside of the function that this call has read.
static void a_first_call_can_be_stopped(void)
{
    Guest guest = with_kinds(NULL);
    JSFunctionBytecode *code = code_of(&guest, "spins");
    JSValue global = JS_GetGlobalObject(guest.ctx), function = JS_GetPropertyStr(guest.ctx, global, "spins");
    JS_FreeValue(guest.ctx, global);
    JS_SetInterruptHandler(guest.rt, stops, NULL);
    for (int turn = 0; turn < 3; turn++) {
        stops_after = turn ? 3 : 0;
        guest.ctx->interrupt_counter = 1;
        CHECK(JS_IsException(JS_Call(guest.ctx, function, JS_UNDEFINED, 0, NULL)));
        JS_FreeValue(guest.ctx, JS_GetException(guest.ctx));
        CHECK(js_is_unread(code) == !turn);
    }
    JS_SetInterruptHandler(guest.rt, NULL, NULL);
    JS_FreeValue(guest.ctx, function);
    CHECK(answers(&guest, "kinds.nested[0](1)(2)(3)", "1,2,3,7,true"));
    ends(&guest);
}

/// The first call of a function, in which the request number `at` for memory fails.
static void first_call_fails(Guest *guest, JSFunctionBytecode *code, JSValue function, long at, int *refusals)
{
    JSMemoryUsage before, after;
    JS_ComputeMemoryUsage(guest->rt, &before);
    JSValue result;
    requests = 0;
    failing = at;
    in_question = code;
    result = JS_Call(guest->ctx, function, JS_UNDEFINED, 0, NULL);
    in_question = NULL;
    failing = 0;
    if (JS_IsException(result) && js_is_unread(code)) {
        ++*refusals;
        JSValue error = JS_GetException(guest->ctx), stack = JS_GetPropertyStr(guest->ctx, error, "stack");
        const char *text = JS_ToCString(guest->ctx, stack);
        CHECK(JS_IsError(error));
        CHECK(strstr(text, "layer.js:") || code->func_kind != JS_FUNC_NORMAL);
        JS_FreeCString(guest->ctx, text);
        JS_FreeValue(guest->ctx, stack);
        JS_FreeValue(guest->ctx, error);
        JS_FreeValueRT(guest->rt, guest->ctx->error_back_trace);
        guest->ctx->error_back_trace = JS_UNDEFINED;
        CHECK(!code->vardefs && !code->closure_var && !code->cpool_count && code->byte_code_len == 1);
        JS_ComputeMemoryUsage(guest->rt, &after);
        CHECK(after.js_func_count == before.js_func_count && after.js_func_size == before.js_func_size && after.js_func_code_size == before.js_func_code_size);
    } else if (JS_IsException(result)) {
        JS_FreeValue(guest->ctx, JS_GetException(guest->ctx));
    }
    JS_FreeValue(guest->ctx, result);
}

/// Without the functions whose constants are arrays if each object is born after a collection: resize_properties() throws while its shape stands in no
/// list, and the collection for the error object meets it.
static void each_request_of_a_first_call_can_fail(void)
{
    static const JSMallocFunctions poor = { poor_calloc, poor_malloc, poor_free, poor_realloc, js__malloc_usable_size };
#ifdef FORCE_GC_AT_MALLOC
    static const char *const names[] = { "constants", "nested", "calls", "throws", "generator", "later", "stream", "plain" };
#else
    static const char *const names[] = { "constants", "sameTexts", "tagged", "nested", "calls", "throws", "generator", "later", "stream", "plain" };
#endif
    for (int i = 0; i < countof(names); i++) {
        char source[100];
        int refusals = 0;
        Guest guest = with_kinds(&poor);
        snprintf(source, sizeof(source), "kinds.%s[0]", names[i]);
        JSFunctionBytecode *code = code_of(&guest, source);
        JSValue function = JS_Eval(guest.ctx, source, strlen(source), "asks.js", JS_EVAL_TYPE_GLOBAL);
        for (long at = 1; js_is_unread(code) && at < 1000; at++)
            first_call_fails(&guest, code, function, at, &refusals);
        CHECK(!js_is_unread(code) && (refusals >= 1 || !JS_ARENA_LARGE_BLOCKS_ONLY));
        JS_FreeValue(guest.ctx, function);
        free(answer(&guest, "0"));
        snprintf(source, sizeof(source), "String(kinds.%s[1](kinds.%s[0])) === kinds.%s[2]", names[i], names[i], names[i]);
        CHECK(answers(&guest, source, "true"));
        CHECK(all_jobs_run(&guest));
        ends(&guest);
    }
}

/// The limit is reached at the first call. With a higher one the same function runs.
static void a_first_call_can_reach_the_limit(void)
{
    Guest guest = with_kinds(NULL);
    JSFunctionBytecode *code = code_of(&guest, "kinds.constants[0]");
    JSValue function = JS_Eval(guest.ctx, "kinds.constants[0]", 18, "asks.js", JS_EVAL_TYPE_GLOBAL);
    JS_SetMemoryLimit(guest.rt, 1);
    JSValue result = JS_Call(guest.ctx, function, JS_UNDEFINED, 0, NULL);
    JS_SetMemoryLimit(guest.rt, 0);
    CHECK((JS_IsException(result) && js_is_unread(code)) || !JS_ARENA_LARGE_BLOCKS_ONLY);
    JS_FreeValue(guest.ctx, result);
    JS_FreeValue(guest.ctx, JS_GetException(guest.ctx));
    JS_FreeValue(guest.ctx, function);
    CHECK(answers(&guest, "kinds.constants[1](kinds.constants[0]) === kinds.constants[2]", "true") && !js_is_unread(code));
    ends(&guest);
}

static Guest *enters;
static JSFunctionBytecode *entered_code;
static JSValue entered;
static int entries;

static void *entering_malloc(void *opaque, size_t size)
{
    if (enters && js_is_unread(entered_code) && ++requests == failing) {
        Guest *guest = enters;
        enters = NULL;
        JSValue result = JS_Call(guest->ctx, entered, JS_UNDEFINED, 0, NULL);
        entries += !JS_IsException(result);
        JS_FreeValue(guest->ctx, result);
    }
    return malloc(size);
}

static void *entering_calloc(void *opaque, size_t count, size_t size)
{
    void *block = entering_malloc(opaque, count * size);
    return block ? memset(block, 0, count * size) : NULL;
}

static void *entering_realloc(void *opaque, void *p, size_t size) { return realloc(p, size); }

/// The host's allocator calls the function that is just being read, at each request for memory once.
static void a_function_is_called_while_it_is_read(void)
{
    static const JSMallocFunctions entering = { entering_calloc, entering_malloc, poor_free, entering_realloc, js__malloc_usable_size };
    static const char *const names[] = { "sameTexts", "tagged", "constants" };
    for (int i = 0; i < countof(names); i++) {
        char source[100], asks[100];
        bool is_done = false;
        snprintf(source, sizeof(source), "kinds.%s[0]", names[i]);
        snprintf(asks, sizeof(asks), "String(kinds.%s[1](kinds.%s[0])) === kinds.%s[2]", names[i], names[i], names[i]);
        for (long at = 1; !is_done; at++) {
            Guest guest = with_kinds(&entering);
            entered_code = code_of(&guest, source);
            entered = JS_Eval(guest.ctx, source, strlen(source), "asks.js", JS_EVAL_TYPE_GLOBAL);
            CHECK(js_is_unread(entered_code));
            requests = entries = 0;
            failing = at;
            enters = &guest;
            JSValue result = JS_Call(guest.ctx, entered, JS_UNDEFINED, 0, NULL);
            is_done = enters != NULL;
            enters = NULL;
            failing = 0;
            CHECK(!JS_IsException(result) && !js_is_unread(entered_code) && entries == !is_done);
            JS_FreeValue(guest.ctx, result);
            JS_FreeValue(guest.ctx, entered);
            CHECK(answers(&guest, asks, "true"));
            ends(&guest);
            CHECK(!is_done || at > 3 || !JS_ARENA_LARGE_BLOCKS_ONLY);
        }
    }
}

/// Whoever writes a function that nobody has called gets the same bytes, or an error if there is no memory to read it.
static void the_writer_reads_what_is_unread(void)
{
    static const JSMallocFunctions poor = { poor_calloc, poor_malloc, poor_free, poor_realloc, js__malloc_usable_size };
    Bytes bytes = compiled_text(kinds, sizeof(kinds) - 1, JS_WRITE_OBJ_IMAGE, JS_EVAL_TYPE_GLOBAL);
    JSCodeImage *image = JS_NewCodeImage(bytes.at, bytes.size);
    Guest guest = born(&poor);
    JSValue code = JS_ReadCodeImage(guest.ctx, image, 0);
    size_t size;
    int refusals = 0;
    for (long at = 1; at < 400; at += 1 + at / 20) {
        requests = 0;
        failing = at;
        uint8_t *lost = JS_WriteObject(guest.ctx, &size, code, JS_WRITE_OBJ_BYTECODE | JS_WRITE_OBJ_IMAGE);
        failing = 0;
        refusals += !lost;
        js_free(guest.ctx, lost);
        JS_FreeValue(guest.ctx, JS_GetException(guest.ctx));
    }
    uint8_t *written = JS_WriteObject(guest.ctx, &size, code, JS_WRITE_OBJ_BYTECODE | JS_WRITE_OBJ_IMAGE);
    CHECK((refusals > 20 || !JS_ARENA_LARGE_BLOCKS_ONLY) && written && size == bytes.size && !memcmp(written, bytes.at, size));
    CHECK(unread_functions(&guest) == 0);
    js_free(guest.ctx, written);
    CHECK(runs(&guest, code));
    ends(&guest);
    JS_FreeCodeImage(image);
    free(bytes.at);
}

/// A name that is a symbol is another one each time it is read, so all of such an image is read at once.
static void an_image_with_a_symbol_is_read_at_once(void)
{
    Bytes bytes = compiled_text(kinds, sizeof(kinds) - 1, JS_WRITE_OBJ_IMAGE, JS_EVAL_TYPE_GLOBAL);
    JSCodeImage *image = JS_NewCodeImage(bytes.at, bytes.size);
    uint32_t last = image->names[image->name_count - 1];
    CHECK(image->names != NULL && image->begin > last && bytes.at[last] == JS_ATOM_TYPE_STRING);
    JS_FreeCodeImage(image);
    memset(bytes.at + 1, 0xff, 4);
    bytes.at[last] = JS_ATOM_TYPE_SYMBOL;
    image = JS_NewCodeImage(bytes.at, bytes.size);
    CHECK(image->names == NULL);
    Guest guest = born(NULL);
    JSValue code = JS_ReadCodeImage(guest.ctx, image, 0);
    CHECK(!JS_IsException(code) && unread_functions(&guest) == 0);
    JS_FreeValue(guest.ctx, code);
    ends(&guest);
    JS_FreeCodeImage(image);
    free(bytes.at);
}

static int64_t code_size(const Guest *guest)
{
    int64_t size = 0;
    struct list_head *at;
    list_for_each(at, &guest->rt->gc_obj_list) {
        const JSFunctionBytecode *code = (JSFunctionBytecode *)list_entry(at, JSGCObjectHeader, link);
        if (JS_GC_TYPE(&code->header) == JS_GC_OBJ_TYPE_FUNCTION_BYTECODE && !code->read_only_bytecode && !js_is_unread(code))
            size += code->byte_code_len;
    }
    return size;
}

/// All bodies are read, and then the functions go with their names.
static void names_go_with_the_functions(void)
{
    Bytes bytes = compiled_text(kinds, sizeof(kinds) - 1, JS_WRITE_OBJ_IMAGE, JS_EVAL_TYPE_GLOBAL);
    JSCodeImage *image = JS_NewCodeImage(bytes.at, bytes.size);
    Guest guest = born(NULL);
    for (int turn = 0; turn < 2; turn++) {
        const int before = guest.rt->atom_count;
        size_t size;
        JSValue code = JS_ReadCodeImage(guest.ctx, image, 0);
        CHECK(guest.rt->atom_count > before);
        const int little = guest.rt->atom_count;
        js_free(guest.ctx, JS_WriteObject(guest.ctx, &size, code, JS_WRITE_OBJ_BYTECODE));
        CHECK(guest.rt->atom_count > little + 20);
        JS_FreeValue(guest.ctx, code);
        CHECK(guest.rt->atom_count == before);
    }
    ends(&guest);
    JS_FreeCodeImage(image);
    free(bytes.at);
}

/// The table of names is full, so a new name asks for a larger one.
static void a_name_can_find_no_memory(void)
{
    static const JSMallocFunctions poor = { poor_calloc, poor_malloc, poor_free, poor_realloc, js__malloc_usable_size };
    int refusals = 0;
    Guest guest = with_kinds(&poor);
    JSFunctionBytecode *code = code_of(&guest, "kinds.wide[0]");
    JSValue function = JS_Eval(guest.ctx, "kinds.wide[0]", 13, "asks.js", JS_EVAL_TYPE_GLOBAL);
    JSAtom kept[4000];
    int count = 0;
    while (guest.rt->atom_free_index && count < countof(kept)) {
        char name[20];
        snprintf(name, sizeof(name), "fills %d", count);
        kept[count++] = JS_NewAtom(guest.ctx, name);
    }
    CHECK(!guest.rt->atom_free_index);
    for (long at = 1; js_is_unread(code) && at < 100; at++)
        first_call_fails(&guest, code, function, at, &refusals);
    CHECK(!js_is_unread(code) && (refusals >= 4 || !JS_ARENA_LARGE_BLOCKS_ONLY));
    while (count > 0)
        JS_FreeAtom(guest.ctx, kept[--count]);
    JS_FreeValue(guest.ctx, function);
    CHECK(answers(&guest, "kinds.wide[0]()", "2"));
    ends(&guest);
}

/// Each unread function in turn says that its body goes on behind the end of the image. Who reads the function around it hears of that.
static void a_body_that_is_too_long_is_refused(void)
{
    Bytes bytes = compiled_text(kinds, sizeof(kinds) - 1, JS_WRITE_OBJ_IMAGE, JS_EVAL_TYPE_GLOBAL);
    JSCodeImage *image = JS_NewCodeImage(bytes.at, bytes.size);
    Guest guest = born(NULL);
    CHECK(runs(&guest, JS_ReadCodeImage(guest.ctx, image, 0)));
    memset(bytes.at + 1, 0xff, 4);
    struct list_head *at;
    int count = 0;
    list_for_each(at, &guest.rt->gc_obj_list) {
        const JSFunctionBytecode *code = (JSFunctionBytecode *)list_entry(at, JSGCObjectHeader, link);
        if (JS_GC_TYPE(&code->header) != JS_GC_OBJ_TYPE_FUNCTION_BYTECODE || !js_is_unread(code))
            continue;
        uint8_t *size = bytes.at + (code->unread - image->bytes) - 4;
        const uint32_t was = get_u32(size);
        CHECK(was > 0 && was < bytes.size);
        put_u32(size, bytes.at + bytes.size - size - 3);
        JSCodeImage *wrong = JS_NewCodeImage(bytes.at, bytes.size);
        JSValue read = JS_ReadCodeImage(ctx, wrong, 0);
        read = JS_IsException(read) ? read : JS_EvalFunction(ctx, read);
        CHECK(JS_IsException(read));
        JSValue error = JS_GetException(ctx), message = JS_GetPropertyStr(ctx, error, "message");
        const char *text = JS_ToCString(ctx, message);
        CHECK(!strcmp(text, "read after the end of the buffer"));
        JS_FreeCString(ctx, text);
        JS_FreeValue(ctx, message);
        JS_FreeValue(ctx, error);
        JS_FreeCodeImage(wrong);
        put_u32(size, was);
        count++;
    }
    CHECK(count > 30);
    ends(&guest);
    JS_FreeCodeImage(image);
    free(bytes.at);
}

/// Every name in it is one that the engine has from birth, so its own list of names is empty.
static void an_image_can_have_no_names(void)
{
    static const char source[] = "(() => () => 42)";
    Bytes bytes = compiled_text(source, sizeof(source) - 1, JS_WRITE_OBJ_IMAGE | JS_WRITE_OBJ_STRIP_DEBUG, JS_EVAL_TYPE_GLOBAL);
    JSCodeImage *image = JS_NewCodeImage(bytes.at, bytes.size);
    CHECK(image->name_count == 0 && image->names);
    Guest guest = born(NULL);
    JSValue code = JS_ReadCodeImage(guest.ctx, image, 0);
    CHECK(unread_functions(&guest) == 1);
    JSValue outer = JS_EvalFunction(guest.ctx, code), inner = JS_Call(guest.ctx, outer, JS_UNDEFINED, 0, NULL);
    CHECK(unread_functions(&guest) == 1);
    JSValue result = JS_Call(guest.ctx, inner, JS_UNDEFINED, 0, NULL);
    CHECK(JS_VALUE_GET_TAG(result) == JS_TAG_INT && JS_VALUE_GET_INT(result) == 42 && unread_functions(&guest) == 0);
    JS_FreeValue(guest.ctx, inner);
    JS_FreeValue(guest.ctx, outer);
    ends(&guest);
    JS_FreeCodeImage(image);
    free(bytes.at);
}

/// The reader of ordinary bytecode refuses it, so an image of it is refused as well.
static void an_image_can_have_too_many_names(void)
{
    enum { NAMES = 1000 * 1000 + 1 };
    uint8_t *bytes = calloc(NAMES + 64, 1), *end = bytes + 5;
    bytes[0] = BC_VERSION;
    memset(bytes + 1, 0xff, 4);
    for (uint32_t left = NAMES; left; left >>= 7)
        *end++ = (left & 0x7f) | (left > 0x7f ? 0x80 : 0);
    memset(end, 0x80 | JS_ATOM_null, NAMES);
    JSCodeImage *image = JS_NewCodeImage(bytes, NAMES + 64);
    JSValue read = JS_ReadCodeImage(ctx, image, 0);
    CHECK(JS_IsException(read));
    JSValue error = JS_GetException(ctx), message = JS_GetPropertyStr(ctx, error, "message");
    const char *text = JS_ToCString(ctx, message);
    CHECK(strstr(text, "unreasonable atom count"));
    JS_FreeCString(ctx, text);
    JS_FreeValue(ctx, message);
    JS_FreeValue(ctx, error);
    JS_FreeCodeImage(image);
    free(bytes);
}

/// Memory is counted without a body and with one, and a runtime that calls little pays little.
static void what_is_not_called_costs_its_head(void)
{
    Bytes bytes[] = { compiled_text(kinds, sizeof(kinds) - 1, 0, JS_EVAL_TYPE_GLOBAL), compiled_text(kinds, sizeof(kinds) - 1, JS_WRITE_OBJ_IMAGE, JS_EVAL_TYPE_GLOBAL) };
    JSMemoryUsage usage[2];
    for (int i = 0; i < 2; i++) {
        JSCodeImage *image = JS_NewCodeImage(bytes[i].at, bytes[i].size);
        Guest guest = born(NULL);
        CHECK(runs(&guest, JS_ReadCodeImage(guest.ctx, image, 0)));
        JS_ComputeMemoryUsage(guest.rt, &usage[i]);
        CHECK(usage[i].js_func_code_size == code_size(&guest));
        if (i) {
            JSMemoryUsage after;
            CHECK(answers(&guest, "kinds.constants[1](kinds.constants[0]) === kinds.constants[2]", "true"));
            JS_ComputeMemoryUsage(guest.rt, &after);
            CHECK(after.js_func_code_size == code_size(&guest));
            CHECK(after.js_func_code_size > usage[i].js_func_code_size && after.js_func_size > usage[i].js_func_size);
        }
        ends(&guest);
        JS_FreeCodeImage(image);
        free(bytes[i].at);
    }
    CHECK(usage[1].js_func_code_size < usage[0].js_func_code_size / 2 && usage[1].js_func_size < usage[0].js_func_size);
    CHECK(usage[1].malloc_size + 5000 < usage[0].malloc_size && usage[1].atom_count + 20 < usage[0].atom_count);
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
        { "a function is read when it is called", a_function_is_read_when_it_is_called },
        { "closures are made of unread functions", closures_are_made_of_unread_functions },
        { "a runtime has two contexts", a_runtime_has_two_contexts },
        { "a runtime has two images", a_runtime_has_two_images },
        { "a first instruction sees the right stack", a_first_instruction_sees_the_right_stack },
        { "machine code calls an unread function", machine_code_calls_an_unread_function },
        { "a first call can be stopped", a_first_call_can_be_stopped },
        { "each request of a first call can fail", each_request_of_a_first_call_can_fail },
        { "a first call can reach the limit", a_first_call_can_reach_the_limit },
        { "a function is called while it is read", a_function_is_called_while_it_is_read },
        { "the writer reads what is unread", the_writer_reads_what_is_unread },
        { "an image with a symbol is read at once", an_image_with_a_symbol_is_read_at_once },
        { "names go with the functions", names_go_with_the_functions },
        { "a name can find no memory", a_name_can_find_no_memory },
        { "a body that is too long is refused", a_body_that_is_too_long_is_refused },
        { "an image can have no names", an_image_can_have_no_names },
        { "an image can have too many names", an_image_can_have_too_many_names },
        { "what is not called costs its head", what_is_not_called_costs_its_head },
        { "threads read and free at the same time", threads_read_and_free_at_the_same_time },
    };
    return run_tests(tests, countof(tests), NULL);
}
