/// WebAssembly inside of the engine (`../wasm/`). `wasm/judge.ts` says how the stock `bun` is asked for what is right.
#ifndef _WIN32
#include <stdbool.h>
#include <stdint.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <unistd.h>

/// What the system refuses while a test asks for it: reservations above a size, and making exactly so many bytes usable.
static size_t most_mapped = SIZE_MAX, refused_pages;
static uint64_t pretended_limit;
static int pretended_kind = -1;
static bool no_remap;

static int test_getrlimit(int what, struct rlimit *limit)
{
    int said = getrlimit(what, limit);
    if (what == pretended_kind && pretended_limit)
        limit->rlim_cur = pretended_limit;
    return said;
}

static void *test_mmap(void *at, size_t size, int protection, int flags, int file, off_t offset)
{
    if (protection == PROT_NONE && size > most_mapped)
        return MAP_FAILED;
    return mmap(at, size, protection, flags, file, offset);
}

static int test_mprotect(void *at, size_t size, int protection)
{
    return size == refused_pages ? -1 : mprotect(at, size, protection);
}

#ifdef MREMAP_MAYMOVE
static void *test_mremap(void *at, size_t from, size_t to, int flags)
{
    return no_remap ? MAP_FAILED : mremap(at, from, to, flags);
}
#define mremap(...) test_mremap(__VA_ARGS__)
#endif

#define mmap(...) test_mmap(__VA_ARGS__)
#define mprotect(...) test_mprotect(__VA_ARGS__)
#define getrlimit(...) test_getrlimit(__VA_ARGS__)
#endif
#include "harness.h"
#include "programs.h"
#include <pthread.h>

#ifdef FORCE_GC_AT_MALLOC
#define MODULES 12
#define ROUNDS 200
#else
#define MODULES 150
#define ROUNDS 20000
#endif

void Bun__WTFStringImpl__destroy(LkStringImpl *impl) {}

static DynBuf printed;

static JSValue wasm_test_print(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    for (int i = 0; i < argc; i++) {
        const char *text = JS_ToCString(ctx, argv[i]);
        if (!text)
            return JS_EXCEPTION;
        dbuf_printf(&printed, "%s", i ? " " : "");
        dbuf_putstr(&printed, text);
        JS_FreeCString(ctx, text);
    }
    dbuf_putc(&printed, '\n');
    return JS_UNDEFINED;
}

/// Whether a script has thrown. Says what, and lets go of it.
static bool has_thrown(JSContext *ctx)
{
    if (!JS_HasException(ctx))
        return false;
    JSValue error = JS_GetException(ctx);
    const char *text = JS_ToCString(ctx, error);
    printf("     threw: %s\n", text ? text : "?");
    JS_FreeCString(ctx, text);
    JS_FreeValue(ctx, error);
    return true;
}

static void run_script(const uint8_t *text, size_t size, const char *name)
{
    JSValue global = JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx, global, "print", JS_NewCFunction(ctx, wasm_test_print, "print", 1));
    JS_FreeValue(ctx, global);
    dbuf_init(&printed);
    JSValue result = JS_Eval(ctx, (const char *)text, size, name, JS_EVAL_TYPE_GLOBAL);
    CHECK(!has_thrown(ctx));
    JS_FreeValue(ctx, result);
    jobs();
}

static JSValue collect_now(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    JS_RunGC(rt);
    return JS_UNDEFINED;
}

/// The helpers for modules that are written by hand.
static void helpers(void)
{
    JSValue global = JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx, global, "collectNow", JS_NewCFunction(ctx, collect_now, "collectNow", 0));
    JS_FreeValue(ctx, global);
    js("globalThis.leb = n => { const o = []; do { let b = n & 127; n >>>= 7; if (n) b |= 128; o.push(b); } while (n); return o; };"
       "globalThis.str = s => [...leb(s.length), ...Array.from(s, c => c.charCodeAt(0))];"
       "globalThis.vec = a => [...leb(a.length), ...a.flat()];"
       "globalThis.sec = (id, b) => [id, ...leb(b.length), ...b];"
       "globalThis.mod = (...s) => new Uint8Array([0, 0x61, 0x73, 0x6d, 1, 0, 0, 0, ...s.flat()]);"
       "globalThis.type = (p, r) => [0x60, ...vec(p.map(x => [x])), ...vec(r.map(x => [x]))];"
       "globalThis.body = (...b) => { const c = [0, ...b.flat(), 0x0b]; return [...leb(c.length), ...c]; };"
       "globalThis.sized = b => [...leb(b.length), ...b];"
       "globalThis.make = (bytes, imports) => new WebAssembly.Instance(new WebAssembly.Module(bytes), imports).exports;"
       "globalThis.fails = run => { try { run(); return 'nothing'; } catch (e) { return e.name; } };"
       "globalThis.I = 0x7f; globalThis.L = 0x7e; globalThis.F = 0x7d; globalThis.D = 0x7c; globalThis.FR = 0x70; globalThis.ER = 0x6f; 0");
    CHECK(!has_thrown(ctx));
}

/// Every line that a script prints is the one of the stock `bun`.
static void compare_lines(const uint8_t *script, size_t size, const char *name, const uint8_t *expected)
{
    const char *want = (const char *)expected, *got;
    int wrong = 0;

    run_script(script, size, name);
    dbuf_putc(&printed, '\0');
    got = (const char *)printed.buf;
    while (*want || *got) {
        size_t a = strcspn(want, "\n"), b = strcspn(got, "\n");
        if ((a != b || memcmp(want, got, a)) && wrong++ < 5)
            printf("     bun:  %.*s\n     here: %.*s\n", (int)a, want, (int)b, got);
        want += a + (want[a] == '\n');
        got += b + (got[b] == '\n');
    }
    CHECK(wrong == 0);
    dbuf_free(&printed);
}

/// Machine code remembers what functions answer that only look. A call into WebAssembly is no such function, whatever its memory and globals say.
static void nothing_is_remembered(void)
{
    helpers();
    js("globalThis.x = make(mod(sec(1, vec([type([], [I])])), sec(3, vec([[0], [0]])), sec(5, vec([[0, 1]])), sec(6, vec([[I, 1, 0x41, 0, 0x0b]])),"
       " sec(7, vec([[...str('count'), 0, 0], [...str('look'), 0, 1], [...str('g'), 3, 0], [...str('m'), 2, 0]])),"
       " sec(10, vec([body(0x23, 0, 0x41, 1, 0x6a, 0x24, 0, 0x23, 0), body(0x41, 0, 0x2d, 0, 0)])))); globalThis.view = new Uint8Array(x.m.buffer);"
       "globalThis.asks = o => o.count(); globalThis.looks = o => o.look() === 1; globalThis.reads = o => o.g.value; 0");
    CHECK(!has_thrown(ctx));
    CHECK(holds("{ let right = true; for (let i = 1; i <= 5000; i++) { right &&= asks(x) === i && reads(x) === i; view[0] = i & 1; right &&= looks(x) === !!(i & 1); } right }"));
    js("delete globalThis.x; delete globalThis.view; delete globalThis.asks; delete globalThis.looks; delete globalThis.reads; 0");
}

/// Behind a jump whatever is missing is assumed, but not in a block that begins there. The stock `bun` does not look into such a block, node.js does.
static void blocks_behind_a_jump(void)
{
    helpers();
    js("globalThis.valid = (...code) => WebAssembly.validate(mod(sec(1, vec([type([], [I])])), sec(3, vec([[0]])), sec(10, vec([body(...code)])))); 0");
    CHECK(holds("valid(0x00, 0x6a)"));
    CHECK(holds("valid(0x00, 0x02, I, 0x41, 1, 0x41, 1, 0x6a, 0x0b)"));
    CHECK(holds("!valid(0x00, 0x02, I, 0x41, 1, 0x6a, 0x0b)"));
    CHECK(holds("!valid(0x00, 0x02, I, 0x0b)"));
    CHECK(holds("valid(0x00, 0x04, I, 0x00, 0x05, 0x41, 1, 0x0b)"));
    CHECK(holds("!valid(0x00, 0x04, I, 0x00, 0x05, 0x6a, 0x0b)"));
    CHECK(holds("valid(0x00, 0x03, I, 0x0c, 0, 0x6a, 0x0b)"));
}

/// The host compiles with the options that a bundler writes: strings are imports that nobody gives.
static void strings_as_constants(void)
{
    helpers();
    js("globalThis.bytes = mod(sec(2, vec([[...str('wasm:js/string-constants'), ...str('hi'), 3, ER, 0]])), sec(7, vec([[...str('s'), 3, 0]]))); 0");
    size_t size;
    uint8_t *bytes = JS_GetUint8Array(ctx, &size, lk_decode(js("bytes")));
    JSValue module = JS_CompileWasmModule2(ctx, bytes, size, "wasm:js/string-constants");
    CHECK(!has_thrown(ctx));
    give("compiled", lk_peek(module));
    JS_FreeValue(ctx, module);
    CHECK(holds("new WebAssembly.Instance(compiled, {}).exports.s.value === 'hi' && WebAssembly.Module.imports(compiled).length === 0"));
    bytes = JS_GetUint8Array(ctx, &size, lk_decode(js("bytes")));
    module = JS_CompileWasmModule2(ctx, bytes, size, NULL);
    give("compiled", lk_peek(module));
    JS_FreeValue(ctx, module);
    CHECK(holds("fails(() => new WebAssembly.Instance(compiled, {})) === 'TypeError' && WebAssembly.Module.imports(compiled).length === 1"));
    js("delete globalThis.bytes; delete globalThis.compiled; 0");
}

/// Numbers of any size come in as constants that are exported again.
static void given_constants(void)
{
    helpers();
    CHECK(holds("{ const m = new WebAssembly.Module(mod(sec(2, vec([[...str('h'), ...str('n'), 3, L, 0], [...str('h'), ...str('f'), 3, F, 0]])), sec(6, vec([[L, 0, 0x23, 0, 0x42, 2, 0x7e, 0x0b]])),"
                " sec(7, vec([[...str('n'), 3, 0], [...str('double'), 3, 2], [...str('f'), 3, 1]]))));"
                " const e = new WebAssembly.Instance(m, { h: { n: 2n ** 61n + 1n, f: 0.1 } }).exports;"
                " e.n.value === 2n ** 61n + 1n && e.double.value === 2n ** 62n + 2n && e.f.value === Math.fround(0.1) && new WebAssembly.Instance(m, { h: e }).exports.n === e.n }"));
}

static void interface_lines(void)
{
    compare_lines(interface_js, interface_js_size, "interface.js", expected_txt);
}

/// A million calls: too many for a collection at each allocation, so the unit does not have it there.
#ifndef FORCE_GC_AT_MALLOC
static void vectors(void)
{
    compare_lines(vectors_js, vectors_js_size, "vectors.js", expected_vectors_txt);
}
#endif

/// Random modules give what they give in the stock `bun`.
static void random_modules(void)
{
    size_t stack = rt->stack_size;
    char *source = NULL;
    const char *line = (const char *)random_tsv;
    int size = asprintf(&source, "{ const first = 1, count = %d, mode = 'run';\n%.*s\n}", MODULES, (int)random_js_size, (const char *)random_js), wrong = 0;

    JS_SetMaxStackSize(rt, 6 << 20);
    run_script((const uint8_t *)source, size, "random.js");
    JS_SetMaxStackSize(rt, stack);
    free(source);
    for (size_t at = 0, end; at < printed.size; at = end) {
        uint32_t hash = 2166136261, seed = strtoul((const char *)printed.buf + at, NULL, 10), want_seed, want;
        for (end = at; end < printed.size; end++)
            if (printed.buf[end] == '\n' && (end + 1 == printed.size || printed.buf[end + 1] != ' '))
                break;
        for (size_t i = at; i < end; i++)
            hash = (hash ^ printed.buf[i]) * 16777619;
        end++;
        if (sscanf(line, "%u\t%u", &want_seed, &want) != 2 || want_seed != seed || want != hash) {
            if (wrong++ < 5)
                printf("     module %u is not as in bun\n", seed);
        }
        line += strcspn(line, "\n") + 1;
    }
    CHECK(wrong == 0);
    CHECK(atoi(line) == MODULES + 1);
    dbuf_free(&printed);
}

static void compiled_programs(void)
{
    if (!programs_size) {
        printf("     no wasm-ld when this was built: programs.c is skipped\n");
        return;
    }
    helpers();
    JSValue module = JS_CompileWasmModule(ctx, programs, programs_size);
    CHECK(!JS_IsException(module));
    give("module", lk_peek(module));
    JS_FreeValue(ctx, module);
    js("globalThis.p = new WebAssembly.Instance(module, { host: { add_one: x => x + 1 } }).exports; 0");
    CHECK(holds("p.collatz(1000) === 59431"));
    CHECK(holds("p.fib(15) === 610"));
    CHECK(holds("p.mandelbrot(20, 200) === 109"));
    CHECK(holds("p.primes(100000) === 9592"));
    CHECK(holds("[0, 1, 2, 3].map(i => p.apply(i, 7)).join() === '14,49,-7,8'"));
    CHECK(holds("[0, 1, 2, 3, 4, 5, 8, -1].map(p.choose).join() === '10,21,35,41,-1,57,83,-1'"));
    CHECK(holds("p.half(3) === 1.5 && p.divide(-7n, 2n) === -3n && p.divide(2n ** 63n, 1n) === -(2n ** 63n)"));
    CHECK(holds("fails(() => p.divide(1n, 0n)) === 'RuntimeError' && fails(() => p.divide(1, 1n)) === 'TypeError'"));
    CHECK(holds("{ const at = p.message_at(); new Uint8Array(p.memory.buffer).set([97, 98, 99], at); p.sha256(3, 1);"
                " new DataView(p.memory.buffer).getUint32(p.digest_at(), true) === 0xba7816bf; }"));
    js("delete globalThis.p; delete globalThis.module; 0");
}

static int asked_to_stop;
static int stop_soon(JSContext *ctx, void *opaque)
{
    return ++asked_to_stop > 3;
}

/// Endless loops and calls end when the host says so, no `catch` sees it, and everything works afterwards.
static void stopping(void)
{
    helpers();
    js("globalThis.x = make(mod(sec(1, vec([type([], [])])), sec(3, vec([[0], [0], [0]])),"
       " sec(7, vec([[...str('loop'), 0, 0], [...str('table'), 0, 1], [...str('back'), 0, 2]])),"
       " sec(10, vec([body(0x03, 0x40, 0x0c, 0, 0x0b), body(0x03, 0x40, 0x41, 0, 0x0e, 1, 0, 0, 0x0b), body(0x03, 0x40, 0x41, 1, 0x0d, 0, 0x0b)])))); 0");
    CHECK(!has_thrown(ctx));
    JS_SetInterruptHandler(rt, stop_soon, NULL);
    const char *endless[] = { "try { x.loop() } catch { globalThis.caught = 1 }", "try { x.table() } finally { globalThis.caught = 1 }", "x.back()", "[1].map(x.loop)" };
    for (size_t i = 0; i < countof(endless); i++) {
        asked_to_stop = 0;
        CHECK(js(endless[i]) == LK_EMPTY);
        CHECK(asked_to_stop == 4);
        JSValue error = JS_GetException(ctx);
        CHECK(JS_IsUncatchableError(error));
        JS_FreeValue(ctx, error);
    }
    JS_SetInterruptHandler(rt, NULL, NULL);
    CHECK(holds("globalThis.caught === undefined"));
    CHECK(rt->wasm->top == NULL);
    js("delete globalThis.x; 0");
}

/// How often the host is asked until `source` ends, or -1 if it ends in another way than it should. After `most` questions the host says stop.
static int asked_during(const char *source, int most)
{
    asked_to_stop = 3 - most;
    JS_SetInterruptHandler(rt, stop_soon, NULL);
    JSValue result = JS_Eval(ctx, source, strlen(source), "costly.js", JS_EVAL_TYPE_GLOBAL);
    JS_SetInterruptHandler(rt, NULL, NULL);
    int asked = asked_to_stop - (3 - most);
    bool is_stopped = JS_IsException(result);
    JS_FreeValue(ctx, result);
    if (is_stopped) {
        JSValue error = JS_GetException(ctx);
        if (!JS_IsUncatchableError(error))
            asked = -1;
        JS_FreeValue(ctx, error);
    }
    return is_stopped == (asked > most) ? asked : -1;
}

/// A stranger's module: a few bytes that cost much are asked about while they are compiled, made and run, and take no more memory than others.
static void costly_modules(void)
{
#ifdef FORCE_GC_AT_MALLOC
    const char *scale = "globalThis.scale = 0.02; 0";
#else
    const char *scale = "globalThis.scale = 1; 0";
#endif
    helpers();
    js(scale);
    js("globalThis.rep = (b, n) => Array(Math.ceil(n * scale)).fill(b).flat(); globalThis.wide = (p, r) => type(Array(p).fill(I), Array(r).fill(I));"
       "globalThis.unreached = mod(sec(1, vec([wide(1000, 1000), type([], [])])), sec(3, vec([[0], [1]])), sec(10, vec([body(0x00), body(0x00, rep([0x10, 0, 0x0c, 0], 20000))])));"
       "globalThis.variables = (n => mod(sec(1, vec([type([], [])])), sec(3, vec(Array(n).fill([0]))), sec(10, vec(Array(n).fill([6, 1, 0xd0, 0x86, 3, I, 0x0b])))))(Math.ceil(2000 * scale));"
       "globalThis.jumps = mod(sec(1, vec([wide(0, 1000)])), sec(3, vec([[0]])), sec(10, vec([body(0x02, 0, 0x41, 1, Array(1000).fill([0x41, 1]).flat(), rep([0x41, 0, 0x0d, 0], 5000), 0x0c, 0, 0x0b)])));"
       "globalThis.table = mod(sec(1, vec([wide(0, 1000)])), sec(3, vec([[0]])), sec(10, vec([body(Array(500).fill([0x02, 0]).flat(), 0x41, 1, Array(1000).fill([0x41, 1]).flat(),"
       " 0x41, 0, 0x0e, leb(499), Array.from({ length: 500 }, (_, i) => leb(i)).flat(), Array(500).fill(0x0b))])));"
       "globalThis.globals = (n => mod(sec(6, vec(Array(n).fill([I, 0, 0x41, 0, 0x0b]))), sec(7, vec(Array.from({ length: n }, (_, i) => [...str('g' + i), 3, ...leb(i)])))))(Math.ceil(30000 * scale));"
       "globalThis.bulk = make(mod(sec(1, vec([type([I], [])])), sec(3, vec([[0], [0], [0]])), sec(4, vec([[ER, 0, 0]])), sec(5, vec([[0, ...leb(200)]])),"
       " sec(7, vec([[...str('fill'), 0, 0], [...str('copy'), 0, 1], [...str('table'), 0, 2]])), sec(10, vec(["
       " body(0x03, 0x40, 0x41, 0, 0x41, 1, 0x41, 0x80, 0x80, 0x80, 6, 0xfc, 11, 0, 0x20, 0, 0x41, 1, 0x6b, 0x22, 0, 0x0d, 0, 0x0b),"
       " body(0x03, 0x40, 0x41, 1, 0x41, 0, 0x41, 0x80, 0x80, 0x80, 5, 0xfc, 10, 0, 0, 0x20, 0, 0x41, 1, 0x6b, 0x22, 0, 0x0d, 0, 0x0b),"
       " body(0xd0, ER, 0x41, 0x80, 0x80, 4, 0xfc, 15, 0, 0x1a, 0x03, 0x40, 0x41, 0, 0xd0, ER, 0x41, 0x80, 0x80, 4, 0xfc, 17, 0, 0x20, 0, 0x41, 1, 0x6b, 0x22, 0, 0x0d, 0, 0x0b)])))); 0");
    CHECK(!has_thrown(ctx));
#ifndef FORCE_GC_AT_MALLOC
    CHECK(asked_during("new WebAssembly.Module(unreached); 0", INT_MAX / 2) > 200);
    CHECK(asked_during("new WebAssembly.Module(variables); 0", INT_MAX / 2) > 700);
    CHECK(asked_during("bulk.fill(100)", INT_MAX / 2) >= 20);
    CHECK(asked_during("bulk.copy(100)", INT_MAX / 2) >= 20);
    CHECK(asked_during("bulk.table(300)", INT_MAX / 2) >= 10);
#endif
    CHECK(asked_during("try { new WebAssembly.Module(unreached) } catch { globalThis.caught = 1 }", 1) == 2);
    CHECK(asked_during("try { WebAssembly.validate(variables) } catch { globalThis.caught = 1 }", 1) == 2);
    CHECK(asked_during("WebAssembly.compile(unreached)", 1) == 2);
    CHECK(asked_during("WebAssembly.instantiate(unreached)", 1) == 2);
    CHECK(asked_during("bulk.fill(1000)", 3) == 4);
#ifndef FORCE_GC_AT_MALLOC
    CHECK(asked_during("new WebAssembly.Instance(new WebAssembly.Module(globals))", 3) == 4);
#endif
    CHECK(holds("globalThis.caught === undefined"));
    CHECK(holds("{ const e = new WebAssembly.Instance(new WebAssembly.Module(globals)).exports; Object.keys(e).length === Math.ceil(30000 * scale) && e.g7 !== e.g8 && e.g7.value === 0 }"));
    for (int i = 0; i < 2; i++) {
        size_t before = rt->malloc_state.malloc_size, bytes = JS_VALUE_GET_INT(lk_decode(js(i ? "table.length" : "jumps.length")));
        JSValue module = JS_Eval(ctx, i ? "new WebAssembly.Module(table)" : "new WebAssembly.Module(jumps)", 29, "", JS_EVAL_TYPE_GLOBAL);
        CHECK(!has_thrown(ctx));
        CHECK(rt->malloc_state.malloc_size - before < 30 * bytes);
        JS_FreeValue(ctx, module);
    }
    CHECK(holds("{ let e; try { make(mod(sec(4, vec(Array(3).fill([ER, 0, 0x80, 0xad, 0xe2, 1]))))) } catch (error) { e = error } e instanceof WebAssembly.LinkError }"));
    js("for (const name of ['scale', 'rep', 'wide', 'unreached', 'variables', 'jumps', 'table', 'globals', 'bulk']) delete globalThis[name]; 0");
}

/// Jumps that take several values along, from a place above and in the place itself, with constants and variables among them.
static void jumps_with_values(void)
{
    helpers();
    js("globalThis.f = make(mod(sec(1, vec([type([I, I], [I, L, I]), type([], [I, L, I])])), sec(3, vec([[0], [0], [0]])),"
       " sec(7, vec([[...str('above'), 0, 0], [...str('table'), 0, 1], [...str('back'), 0, 2]])), sec(10, vec(["
       " body(0x02, 1, 0x41, 9, 0x20, 0, 0x42, 5, 0x20, 1, 0x20, 0, 0x0d, 0, 0x21, 0, 0x1a, 0x1a, 0x1a, 0x41, 1, 0x42, 2, 0x41, 3, 0x0b),"
       " body(0x02, 1, 0x02, 1, 0x41, 9, 0x20, 1, 0x42, 7, 0x20, 0, 0x20, 0, 0x0e, 2, 0, 1, 2, 0x0b, 0x21, 0, 0x1a, 0x1a, 0x41, 4, 0x42, 5, 0x41, 6, 0x0b),"
       " body(0x02, 1, 0x20, 0, 0x42, 1, 0x20, 1, 0x41, 7, 0x21, 1, 0x20, 0, 0x0d, 0, 0x0b)])))); 0");
    CHECK(!has_thrown(ctx));
    CHECK(holds("f.above(8, 6).join() === '8,5,6' && f.above(0, 6).join() === '1,2,3'"));
    CHECK(holds("f.table(0, 6).join() === '4,5,6' && f.table(1, 6).join() === '6,7,1' && f.table(2, 6).join() === '6,7,2' && f.table(9, 6).join() === '6,7,9'"));
    CHECK(holds("f.back(8, 6).join() === '8,1,6' && f.back(0, 6).join() === '0,1,6'"));
    js("delete globalThis.f; 0");
}

static JSWasmModule *shared_inside;

/// Shares the module that a script gives, which moves it if nobody but its object uses it.
static JSValue share_now(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    JS_FreeWasmModule(shared_inside);
    shared_inside = JS_ShareWasmModule(ctx, argv[0]);
    return JS_NewString(ctx, "name");
}

static JSValueConst shared_by_handler;
static int share_in_handler(JSContext *ctx, void *opaque)
{
    if (!shared_inside)
        shared_inside = JS_ShareWasmModule(ctx, shared_by_handler);
    return 0;
}

/// The host shares a module while a script asks something of it: in the name of a section, in the options and the imports, in the constructor, and in
/// the interrupt handler. The module moves under the question.
static void shared_while_asked(void)
{
    const char *asks[] = {
        "WebAssembly.Module.customSections(asked, { toString: () => share(asked) }).map(b => new Uint8Array(b).join()).join() === '1,2,3'",
        "(WebAssembly.instantiate(asked, given, { get builtins() { share(asked) } }).then(i => answers.push(i.exports.g.value)), true)",
        "(WebAssembly.instantiate(asked, given, { get importedStringConstants() { share(asked) } }).then(i => answers.push(i.exports.g.value)), true)",
        "new WebAssembly.Instance(asked, { get a() { share(asked); return { get b() { share(asked); return 7 } } } }).exports.g.value === 7",
        "(WebAssembly.instantiate(asked, { get a() { share(asked); return { b: 7 } } }).then(i => answers.push(i.exports.g.value)), true)",
        "Reflect.construct(WebAssembly.Instance, [asked, given], new Proxy(function () {}, { get: (f, name) => (share(asked), f[name]) })).exports === undefined",
        "new WebAssembly.Instance(asked, given).exports.g.value === 7 && share(asked) === 'name' && new WebAssembly.Instance(asked, given).exports.g.value === 7",
    };

    helpers();
    JSValue global = JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx, global, "share", JS_NewCFunction(ctx, share_now, "share", 1));
    JS_FreeValue(ctx, global);
    js("globalThis.fresh = () => new WebAssembly.Module(mod(sec(0, [...str('name'), 1, 2, 3]), sec(2, vec([[...str('a'), ...str('b'), 3, I, 0]])), sec(7, vec([[...str('g'), 3, 0]]))));"
       "globalThis.given = { a: { b: 7 } }; globalThis.answers = []; 0");
    for (size_t i = 0; i < countof(asks); i++) {
        js("globalThis.asked = fresh(); 0");
        CHECK(holds(asks[i]));
        jobs();
        CHECK(shared_inside != NULL);
        JS_FreeWasmModule(shared_inside);
        shared_inside = NULL;
    }
    CHECK(holds("answers.join() === '7,7,7'"));

    js("globalThis.asked = new WebAssembly.Module(mod(sec(6, vec([[I, 0, 0x41, 0, 0x0b]])), sec(7, vec(Array.from({ length: 200 }, (_, i) => [...str('g' + i), 3, 0]))))); 0");
    JSValue asked = JS_Eval(ctx, "asked", 5, "", JS_EVAL_TYPE_GLOBAL);
    shared_by_handler = asked;
    JS_SetInterruptHandler(rt, share_in_handler, NULL);
    ctx->interrupt_counter = 100;
    CHECK(holds("WebAssembly.Module.exports(asked).map(e => e.name).join() === Array.from({ length: 200 }, (_, i) => 'g' + i).join()"));
    JS_SetInterruptHandler(rt, NULL, NULL);
    CHECK(shared_inside != NULL);
    JS_FreeWasmModule(shared_inside);
    shared_inside = NULL;
    JS_FreeValue(ctx, asked);
    js("for (const name of ['asked', 'share', 'fresh', 'given', 'answers']) delete globalThis[name]; 0");
}

/// An imported function that makes the memory larger while a loop runs in it and calls it: the loop goes on in the larger memory. It does so a few times, at
/// every five thousandth call.
static JSValue grow_now(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    static int calls;
    if (calls++ % 5000 || asked_to_stop % 10 == 9)
        return JS_UNDEFINED;
    JSValue result = JS_Eval(ctx, "m.grow(40)", 10, "", JS_EVAL_TYPE_GLOBAL);
    asked_to_stop += JS_VALUE_GET_TAG(result) == JS_TAG_INT;
    JS_FreeValue(ctx, result);
    return JS_UNDEFINED;
}

static void grown_by_an_import_under_a_loop(void)
{
    helpers();
    JSValue global = JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx, global, "growNow", JS_NewCFunction(ctx, grow_now, "growNow", 0));
    JS_FreeValue(ctx, global);
    js("globalThis.x = make(mod(sec(1, vec([type([I], [I]), type([], [])])), sec(2, vec([[...str('h'), ...str('grow'), 0, 1]])), sec(3, vec([[0], [0], [1]])), sec(4, vec([[FR, 0, 1]])), sec(5, vec([[0, 1]])),"
       " sec(7, vec([[...str('loop'), 0, 1], [...str('calls'), 0, 2], [...str('m'), 2, 0]])), sec(9, vec([[0, 0x41, 0, 0x0b, ...vec([[3]])]])), sec(10, vec(["
       " body(0x03, 0x40, 0x10, 0, 0x41, 0, 0x41, 0, 0x28, 2, 0, 0x41, 1, 0x6a, 0x36, 2, 0, 0x20, 0, 0x41, 1, 0x6b, 0x22, 0, 0x0d, 0, 0x0b, 0x41, 0, 0x28, 2, 0),"
       " body(0x03, 0x40, 0x10, 0, 0x10, 3, 0x41, 0, 0x11, 1, 0, 0x20, 0, 0x41, 1, 0x6b, 0x22, 0, 0x0d, 0, 0x0b, 0x41, 0, 0x28, 2, 0),"
       " body(0x41, 0, 0x41, 0, 0x28, 2, 0, 0x41, 1, 0x6a, 0x36, 2, 0)]))), { h: { grow: growNow } }); globalThis.m = x.m; 0");
    CHECK(!has_thrown(ctx));
    asked_to_stop = 0;
    CHECK(holds("x.loop(100000) === 100000"));
    CHECK(asked_to_stop == 9);
    asked_to_stop = 10;
    CHECK(holds("x.calls(60000) === 220000"));
    CHECK(asked_to_stop == 19);
    js("delete globalThis.x; delete globalThis.m; delete globalThis.growNow; 0");
}

/// The host compiles bytes of a buffer in a realm in which a script has put a getter in the place of `WebAssembly`: nobody asks it.
static void getter_for_the_name(void)
{
    JSContext *other = JS_NewContext(rt);
    const char *source = "asked = 0; delete globalThis.WebAssembly; Object.defineProperty(globalThis, 'WebAssembly', { get() { asked++; return 5 }, configurable: true }); 0";

    JS_FreeValue(other, JS_Eval(other, source, strlen(source), "", JS_EVAL_TYPE_GLOBAL));
    JSValue module = JS_CompileWasmModule(other, (const uint8_t *)"\0asm\1\0\0\0", 8);
    CHECK(JS_GetClassID(module) == JS_CLASS_WASM_MODULE);
    JS_FreeValue(other, module);
    JSValue asked = JS_Eval(other, "asked", 5, "", JS_EVAL_TYPE_GLOBAL);
    CHECK(JS_VALUE_GET_INT(asked) == 0);
    JS_FreeContext(other);
}

/// Iterations that never end, of an iterator that no script has written, and calls that each cost much.
static void endless_iterations(void)
{
    helpers();
    js("globalThis.bytes = mod(); globalThis.endless = () => ({ [Symbol.iterator]: () => Array.prototype.values.call({ length: 2 ** 53 - 1 }) });"
       "globalThis.f = make(mod(sec(1, vec([type([], [I, I])])), sec(2, vec([[...str('h'), ...str('f'), 0, 0]])), sec(3, vec([[0]])), sec(7, vec([[...str('f'), 0, 1]])),"
       " sec(10, vec([body(0x10, 0)]))), { h: { f: endless } }).f; 0");
    CHECK(!has_thrown(ctx));
    CHECK(asked_during("WebAssembly.validate(bytes, { builtins: endless() })", 1) == 2);
    CHECK(asked_during("new WebAssembly.Module(bytes, { builtins: endless() })", 1) == 2);
    CHECK(asked_during("WebAssembly.instantiate(bytes, {}, { builtins: endless() })", 1) == 2);
    CHECK(asked_during("f()", 1) == 2);
    CHECK(asked_during("globalThis.closed = 0; WebAssembly.validate(bytes, { builtins: { [Symbol.iterator]: () => { const i = Array.prototype.values.call({ length: 2 ** 53 - 1 });"
                       " i.return = () => { closed = 1 }; return i } } })", 1) == 2);
    CHECK(holds("closed === 0"));
#ifndef FORCE_GC_AT_MALLOC
    CHECK(asked_during("for (let i = 0; i < 100; i++) new WebAssembly.Table({ element: 'externref', initial: 100000 })", INT_MAX / 2) >= 5);
    CHECK(asked_during("{ const m = new WebAssembly.Memory({ initial: 100 }); for (let i = 0; i < 100; i++) m.grow(1) }", INT_MAX / 2) >= 10);
    js("globalThis.wide = mod(sec(1, vec([type([], [])])), sec(3, vec([[0]])), sec(10, vec([body(Array(20000).fill(1))]))); 0");
    CHECK(asked_during("for (let i = 0; i < 200; i++) WebAssembly.validate(wide)", INT_MAX / 2) >= 40);
#endif
    js("for (const name of ['bytes', 'endless', 'f', 'closed', 'wide']) delete globalThis[name]; 0");
}

/// A recursion without an end is a RangeError, within an instance, between two of them and with JavaScript in between.
static void deep_recursion(void)
{
    helpers();
    js("globalThis.alone = make(mod(sec(1, vec([type([I], [I])])), sec(3, vec([[0]])), sec(7, vec([[...str('f'), 0, 0]])),"
       " sec(10, vec([body(0x20, 0, 0x45, 0x04, I, 0x41, 0, 0x05, 0x20, 0, 0x41, 1, 0x6b, 0x10, 0, 0x41, 1, 0x6a, 0x0b)])))).f;"
       "globalThis.outside = make(mod(sec(1, vec([type([I], [I])])), sec(2, vec([[...str('h'), ...str('f'), 0, 0]])), sec(3, vec([[0]])),"
       " sec(7, vec([[...str('f'), 0, 1]])), sec(10, vec([body(0x20, 0, 0x10, 0)]))), { h: { f: x => outside(x + 1) } }).f;"
       "globalThis.table = new WebAssembly.Table({ element: 'anyfunc', initial: 1 });"
       "globalThis.through = () => make(mod(sec(1, vec([type([I], [I])])), sec(2, vec([[...str('h'), ...str('t'), 1, FR, 0, 1]])), sec(3, vec([[0]])),"
       " sec(7, vec([[...str('f'), 0, 0]])), sec(10, vec([body(0x20, 0, 0x41, 0, 0x11, 0, 0)]))), { h: { t: table } }).f; table.set(0, through()); 0");
    CHECK(!has_thrown(ctx));
    CHECK(holds("alone(100) === 100"));
    for (int i = 0; i < 2; i++) {
        CHECK(holds("fails(() => alone(1e9)) === 'RangeError'"));
        CHECK(holds("fails(() => outside(1)) === 'RangeError'"));
        CHECK(holds("fails(() => through()(1)) === 'RangeError'"));
    }
    CHECK(holds("alone(100) === 100"));
    js("table.set(0, null); delete globalThis.alone; delete globalThis.outside; delete globalThis.table; delete globalThis.through; 0");
}

/// A buffer outlives its memory, and growing detaches it.
static void buffers(void)
{
    CHECK(holds("{ let m = new WebAssembly.Memory({ initial: 1 }), b = m.buffer; new Uint8Array(b)[5] = 7; m = null; globalThis.kept = b; true }"));
    collect();
    CHECK(holds("new Uint8Array(kept)[5] === 7 && kept.byteLength === 65536"));
    js("delete globalThis.kept; globalThis.m = new WebAssembly.Memory({ initial: 1, maximum: 40 }); globalThis.view = new Uint8Array(m.buffer); view[9] = 1; 0");
    CHECK(holds("m.grow(1) === 1 && view.length === 0 && new Uint8Array(m.buffer)[9] === 1 && new Uint8Array(m.buffer)[131071] === 0"));
    CHECK(holds("m.grow(20) === 2 && m.grow(8) === 22 && m.buffer.byteLength === 30 * 65536 && new Uint8Array(m.buffer).every((x, i) => x === (i === 9 ? 1 : 0))"));
    CHECK(holds("{ let e; try { m.buffer.transfer() } catch (error) { e = error } e instanceof TypeError && m.buffer.byteLength === 30 * 65536 }"));
    size_t before = rt->malloc_state.malloc_size;
    CHECK(holds("m.grow(10) === 30"));
    CHECK(rt->malloc_state.malloc_size >= before);
    JS_SetMemoryLimit(rt, rt->malloc_state.malloc_size + (1 << 20));
    CHECK(holds("{ let e; try { new WebAssembly.Memory({ initial: 100 }) } catch (error) { e = error } e instanceof RangeError }"));
    JS_SetMemoryLimit(rt, 0);
    js("delete globalThis.m; delete globalThis.view; 0");
    collect();
    CHECK(rt->malloc_state.malloc_size < before - 20 * 65536);
}

typedef struct FrontOfHost {
    JSReallocArrayBufferDataFunc *realloc_func;
    void *opaque;
    void *kept;
} FrontOfHost;

/// As the guard of `glue/buffer.c`: it keeps the bytes that a buffer lets go of.
static void *front_of_host(JSRuntime *rt, void *opaque, void *data, size_t size)
{
    ((FrontOfHost *)opaque)->kept = data;
    return NULL;
}

/// A memory grows while native code reads and writes its bytes. They stay where they are for it, also when the memory itself goes, and a script sees
/// what it writes. `has_front` puts a function of the host behind the buffer, `pages` is what the memory begins with, `more` what it grows by.
static void grow_pinned(bool has_front, int pages, int more, bool memory_goes)
{
    bool stays;
    FrontOfHost front = { 0 };
    char source[200];
    size_t size;

    snprintf(source, sizeof(source), "globalThis.m = new WebAssembly.Memory({ initial: %d }); m.buffer", pages);
    JSValue buffer = JS_Eval(ctx, source, strlen(source), "", JS_EVAL_TYPE_GLOBAL);
    JSArrayBuffer *storage = JS_VALUE_GET_OBJ(buffer)->u.array_buffer;
    uint8_t *bytes = JS_GetArrayBuffer(ctx, &size, buffer);
    CHECK(size == pages * 65536);
    if (size)
        bytes[0] = 1;
    JS_PinArrayBuffer(buffer, 1);
    JSValue named = JS_Eval(ctx, "m", 1, "", JS_EVAL_TYPE_GLOBAL);
    const WasmMemory *memory_of = JS_GetOpaque(named, JS_CLASS_WASM_MEMORY);
    JS_FreeValue(ctx, named);
    stays = memory_of->kind == WASM_IN_RESERVATION && (size_t)(pages + more) * 65536 <= memory_of->room;
    if (has_front) {
        front = (FrontOfHost){ .realloc_func = storage->realloc_func, .opaque = storage->opaque };
        storage->realloc_func = front_of_host;
        storage->opaque = &front;
    }
    snprintf(source, sizeof(source), "m.grow(%d) === %d && m.buffer.byteLength === %d", more, pages, (pages + more) * 65536);
    size_t mark = lk_scope_open(runtime);
    CHECK(holds(source));
    CHECK(storage->detached);
    JSValue memory = JS_GetWasmMemory(ctx, buffer);
    CHECK(lk_peek(memory) == js("m"));
    JS_FreeValue(ctx, memory);
    if (size) {
        CHECK(holds("new Uint8Array(m.buffer)[0] === 1"));
        memset(bytes, 7, size);
        CHECK(holds(stays ? "new Uint8Array(m.buffer)[0] === 7 && new Uint8Array(m.buffer)[65535] === 7"
                          : "new Uint8Array(m.buffer)[0] === 1 && new Uint8Array(m.buffer)[65535] === 0"));
    }
    lk_scope_close(runtime, mark);
    if (memory_goes) {
        js("globalThis.m = null; 0");
        collect();
        CHECK(JS_IsUndefined(JS_GetWasmMemory(ctx, buffer)));
    } else {
        CHECK(holds("m.grow(2) >= 0 && m.grow(30) >= 0"));
    }
    if (size)
        CHECK(bytes[0] == 7 && bytes[size - 1] == 7);
    JS_PinArrayBuffer(buffer, -1);
    if (has_front && front.kept)
        front.realloc_func(rt, front.opaque, front.kept, 0);
    JS_FreeValue(ctx, buffer);
}

static void growing_under_native_code(void)
{
    for (int i = 0; i < 24; i++) {
        size_t mark = lk_scope_open(runtime);
        grow_pinned(i & 1, i >> 1 & 1 ? 2 : 0, i / 8, i >> 2 & 1);
        lk_scope_close(runtime, mark);
    }
    for (int i = 0; i < 4; i++) {
        size_t mark = lk_scope_open(runtime);
        grow_pinned(i & 1, 2, 4200, i >> 1 & 1);
        lk_scope_close(runtime, mark);
    }
    js("delete globalThis.m; 0");
}

/// A buffer knows whose memory it shows, also when growing has detached it, and holds neither the object nor the bytes for that.
static void whose_buffer(void)
{
    js("globalThis.m = new WebAssembly.Memory({ initial: 40 }); globalThis.first = m.buffer; m.grow(1); globalThis.second = m.buffer; 0");
    JSValue memory = JS_GetWasmMemory(ctx, lk_decode(js("first")));
    CHECK(JS_VALUE_GET_TAG(memory) == JS_TAG_OBJECT && lk_peek(memory) == js("m"));
    JS_FreeValue(ctx, memory);
    memory = JS_GetWasmMemory(ctx, lk_decode(js("second")));
    CHECK(JS_VALUE_GET_TAG(memory) == JS_TAG_OBJECT && lk_peek(memory) == js("m"));
    JS_FreeValue(ctx, memory);
    CHECK(JS_IsUndefined(JS_GetWasmMemory(ctx, lk_decode(js("new ArrayBuffer(8)")))));
    CHECK(JS_IsUndefined(JS_GetWasmMemory(ctx, lk_decode(js("m")))) && JS_IsUndefined(JS_GetWasmMemory(ctx, JS_NULL)));
    CHECK(holds("first.byteLength === 0 && second.byteLength === 41 * 65536"));
}

static void nobodys_buffer(void)
{
    js("globalThis.m = null; 0");
    collect();
    CHECK(JS_IsUndefined(JS_GetWasmMemory(ctx, lk_decode(js("first")))) && JS_IsUndefined(JS_GetWasmMemory(ctx, lk_decode(js("second")))));
    CHECK(holds("new Uint8Array(second).every(x => x === 0)"));
}

static void bytes_go_with_the_last_buffer(void)
{
    int64_t before = rt->malloc_state.malloc_size;
    js("globalThis.second = null; 0");
    collect();
    CHECK(rt->malloc_state.malloc_size < before - 40 * 65536);
    js("delete globalThis.first; delete globalThis.second; delete globalThis.m; 0");
}

typedef struct Errand {
    JSWasmModule *module;
    JSRuntime *rt;
    JSContext *ctx;
    bool worked;
} Errand;

/// A value that the test does not keep: a global does.
static JSValue held_by_a_global(const char *expression)
{
    JSValue value = JS_Eval(ctx, expression, strlen(expression), "", JS_EVAL_TYPE_GLOBAL);
    JS_FreeValue(ctx, value);
    return value;
}

static uint8_t *bytes_of(const char *expression)
{
    size_t size;
    JSValue buffer = JS_Eval(ctx, expression, strlen(expression), "", JS_EVAL_TYPE_GLOBAL);
    uint8_t *bytes = JS_GetArrayBuffer(ctx, &size, buffer);
    JS_FreeValue(ctx, buffer);
    return bytes;
}

static WasmMemory *memory_named(const char *name)
{
    return JS_GetOpaque(held_by_a_global(name), JS_CLASS_WASM_MEMORY);
}

static void drop_spares(void)
{
    for (int i = 0; i < WASM_SPARES; i++) {
        WasmSpare *spare = atomic_exchange(&wasm_spares[i], NULL);
        if (spare) {
            wasm_return_to_process(spare->room);
            wasm_free_addresses((uint8_t *)spare, spare->room);
        }
    }
}

/// The address of a memory is the same before and after it has grown, however it was made and however many there are.
static void a_memory_never_moves(void)
{
    static const char *shapes[] = { "{ initial: 1 }", "{ initial: 16 }", "{ initial: 1, maximum: 100 }", "{ initial: 40, maximum: 200 }", "{ initial: 0 }", "{ initial: 0, maximum: 70 }" };

    if (wasm_system_is_limited())
        return;
    collect();
    js("globalThis.others = Array.from({ length: 20 }, () => new WebAssembly.Memory({ initial: 2, maximum: 40 })); 0");
    for (int i = 0; i < countof(shapes); i++) {
        char source[200];
        snprintf(source, sizeof(source), "globalThis.m = new WebAssembly.Memory(%s); if (!m.buffer.byteLength) m.grow(1); m.buffer", shapes[i]);
        uint8_t *first = bytes_of(source);
        CHECK(first != NULL);
        first[0] = 3;
        CHECK(holds("m.grow(1) >= 0 && m.grow(0) >= 0 && m.grow(30) >= 0 && m.grow(1) >= 0"));
        CHECK(bytes_of("m.buffer") == first);
        CHECK(holds("{ const v = new Uint8Array(m.buffer); v[0] === 3 && v[v.length - 1] === 0 }"));
        first[65536] = 5;
        CHECK(holds("new Uint8Array(m.buffer)[65536] === 5"));
        for (int step = 0; step < 30; step++)
            if (!holds("m.grow(1) >= 0"))
                break;
        CHECK(bytes_of("m.buffer") == first);
    }
    helpers();
    js("globalThis.x = make(mod(sec(1, vec([type([I], [I])])), sec(3, vec([[0]])), sec(5, vec([[0, 1]])), sec(7, vec([[...str('g'), 0, 0], [...str('m'), 2, 0]])),"
       " sec(10, vec([body(0x20, 0, 0x40, 0)])))); 0");
    uint8_t *exported = bytes_of("x.m.buffer");
    CHECK(holds("x.g(1) === 1 && x.g(500) === 2 && x.m.grow(3) === 502 && x.g(0) === 505"));
    CHECK(bytes_of("x.m.buffer") == exported);
    js("delete globalThis.m; delete globalThis.x; delete globalThis.others; 0");
}

/// An address that was taken before a memory grew does not lead into the bytes of others.
static void a_stale_address(void)
{
    if (wasm_system_is_limited())
        return;
    collect();
    uint8_t *stale = bytes_of("globalThis.m = new WebAssembly.Memory({ initial: 16 }); m.buffer");
    CHECK(holds("m.grow(1) === 16 && m.grow(2000) === 17"));
    CHECK(holds("{ globalThis.others = Array.from({ length: 100 }, () => new Uint8Array(1 << 20).fill(1)); true }"));
    memset(stale, 9, 1 << 20);
    CHECK(holds("others.every(a => !a.includes(9)) && new Uint8Array(m.buffer)[(1 << 20) - 1] === 9"));
    js("delete globalThis.m; delete globalThis.others; 0");
}

/// Growing costs the bytes that are added, to the byte, and none of them is resident before it is touched.
static void growing_costs_what_is_touched(void)
{
    if (wasm_system_is_limited())
        return;
    collect();
    drop_spares();
    js("globalThis.m = new WebAssembly.Memory({ initial: 1 }); 0");
    collect();
    size_t before = rt->malloc_state.malloc_size;
    CHECK(holds("{ for (let i = 0; i < 200; i++) m.grow(1); true }"));
    collect();
    size_t added = rt->malloc_state.malloc_size - before;
    CHECK(added >= 200 * 65536 && added < 201 * 65536);
#ifdef __linux__
    WasmMemory *memory = memory_named("m");
    size_t page = sysconf(_SC_PAGESIZE), count = memory->size / page, resident = 0;
    unsigned char *pages = malloc(count);
    CHECK(!mincore(memory->data, memory->size, pages));
    for (size_t i = 0; i < count; i++)
        resident += pages[i] & 1;
    CHECK(resident == 0);
    free(pages);
#endif
    js("delete globalThis.m; 0");
    collect();
    CHECK(rt->malloc_state.malloc_size < before + 65536);
}

/// What a memory leaves behind is clear before another one sees it, also in another runtime.
static void reused_addresses_are_clear(void)
{
    static const char take[] = "{ const m = new WebAssembly.Memory({ initial: 1 }); let clear = new Uint8Array(m.buffer).every(x => x === 0);"
                               " m.grow(1); clear && new Uint8Array(m.buffer).every(x => x === 0) }";

    drop_spares();
    CHECK(holds("{ for (let i = 0; i < 12; i++) { const m = new WebAssembly.Memory({ initial: 2 }); new Uint8Array(m.buffer).fill(255); } true }"));
    collect();
    CHECK(holds(take));
    JSRuntime *other = JS_NewRuntime();
    JSContext *other_ctx = JS_NewContext(other);
    JSValue said = JS_Eval(other_ctx, take, strlen(take), "", JS_EVAL_TYPE_GLOBAL);
    CHECK(JS_VALUE_GET_TAG(said) == JS_TAG_BOOL && JS_VALUE_GET_BOOL(said));
    JS_FreeContext(other_ctx);
    JS_FreeRuntime(other);
}

/// A memory that has used up its reservation moves, keeps what it holds and gives the reservation back.
static void moves_when_the_reservation_is_used_up(void)
{
    if (wasm_system_is_limited())
        return;
    collect();
    size_t before = rt->malloc_state.malloc_size;
    uint64_t share = wasm_state(rt)->reserved;
    uint8_t *first = bytes_of("globalThis.m = new WebAssembly.Memory({ initial: 1 }); new Uint8Array(m.buffer)[3] = 4; m.buffer");
    CHECK(memory_named("m")->room == WASM_FIRST_ROOM && rt->wasm->reserved == share + WASM_FIRST_ROOM);
    CHECK(holds("m.grow(4095) === 1") && bytes_of("m.buffer") == first);
    CHECK(holds("m.grow(200) === 4096 && { a: new Uint8Array(m.buffer) }.a[3] === 4 && new Uint8Array(m.buffer)[4296 * 65536 - 1] === 0"));
    CHECK(rt->wasm->reserved == share && bytes_of("m.buffer") != first);
#ifdef MREMAP_MAYMOVE
    CHECK(memory_named("m")->kind == WASM_IN_MAPPING);
#endif
    CHECK(holds("m.grow(100) === 4296 && new Uint8Array(m.buffer)[3] === 4"));
    js("delete globalThis.m; 0");
    collect();
    CHECK(rt->malloc_state.malloc_size < before + 65536);
}

/// Bytes that a buffer has held since before the memory last grew in place stay when the memory moves away from them.
static void held_bytes_stay_when_the_memory_moves(void)
{
    if (wasm_system_is_limited())
        return;
    collect();
    size_t before = rt->malloc_state.malloc_size;
    JSValue first = JS_Eval(ctx, "globalThis.m = new WebAssembly.Memory({ initial: 2 }); m.buffer", 62, "", JS_EVAL_TYPE_GLOBAL);
    size_t size;
    uint8_t *bytes = JS_GetArrayBuffer(ctx, &size, first);
    JS_PinArrayBuffer(first, 1);
    CHECK(holds("m.grow(1) === 2"));
    bytes[0] = 5;
    CHECK(holds("m.grow(4200) === 3 && { a: new Uint8Array(m.buffer) }.a[0] === 5"));
    bytes[0] = 6;
    bytes[size - 1] = 6;
    CHECK(holds("new Uint8Array(m.buffer)[0] === 5 && m.grow(10) === 4203"));
    CHECK(bytes[0] == 6);
    JS_PinArrayBuffer(first, -1);
    JS_FreeValue(ctx, first);
    collect();
    CHECK(memory_named("m")->left == NULL);
    js("delete globalThis.m; 0");
    collect();
    CHECK(rt->malloc_state.malloc_size < before + 65536);
}

/// The memory of a runtime, asked by another realm.
static WasmMemory *memory_of(JSContext *realm, const char *name)
{
    JSValue value = JS_Eval(realm, name, strlen(name), "", JS_EVAL_TYPE_GLOBAL);
    WasmMemory *memory = JS_GetOpaque(value, JS_CLASS_WASM_MEMORY);
    JS_FreeValue(realm, value);
    return memory;
}

static bool says_true(JSContext *realm, const char *source)
{
    JSValue value = JS_Eval(realm, source, strlen(source), "", JS_EVAL_TYPE_GLOBAL);
    bool said = JS_VALUE_GET_TAG(value) == JS_TAG_BOOL && JS_VALUE_GET_BOOL(value);
    JS_FreeValue(realm, value);
    return said;
}

#define GROWS_ALL "{ const all = Array.from({ length: 80 }, () => new WebAssembly.Memory({ initial: 1 })); globalThis.all = all;" \
                  " all.every(m => m.grow(16) === 1) && all[70].grow(4200) === 17 }"

/// A runtime reserves its share and no more, the host can lower it to nothing, and every memory grows all the same.
static void shares_of_a_runtime(void)
{
    static const uint64_t limits[] = { WASM_RUNTIME_BYTES, WASM_FIRST_ROOM, 0 };

    collect();
    drop_spares();
    for (int i = 0; i < countof(limits); i++) {
        JSRuntime *other = JS_NewRuntime();
        JSContext *other_ctx = JS_NewContext(other);
        uint64_t held = atomic_load(&wasm_reserved_of_all);
        if (i)
            CHECK(!JS_SetWasmReservationLimit(other, limits[i]));
        CHECK(says_true(other_ctx, GROWS_ALL));
        uint64_t most = wasm_system_is_limited() ? 0 : limits[i];
        CHECK(atomic_load(&wasm_reserved_of_all) - held <= most);
        CHECK(!other->wasm ? !most : other->wasm->reserved <= most);
        JS_FreeContext(other_ctx);
        JS_FreeRuntime(other);
        drop_spares();
    }
    JSRuntime *other = JS_NewRuntime();
    JSContext *other_ctx = JS_NewContext(other);
    CHECK(says_true(other_ctx, "globalThis.small = Array.from({ length: 100 }, () => new WebAssembly.Memory({ initial: 1, maximum: 2 })); small.every(m => m.grow(1) === 1)"));
    CHECK(wasm_system_is_limited() || (other->wasm->reservations == WASM_RUNTIME_RESERVATIONS && memory_of(other_ctx, "small[99]")->kind == WASM_IN_BLOCK));
    JS_FreeContext(other_ctx);
    JS_FreeRuntime(other);
    drop_spares();
}

/// All runtimes together have a bound of addresses and one of reservations.
static void bounds_of_the_process(void)
{
    collect();
    drop_spares();
    uint64_t bytes = atomic_load(&wasm_reserved_of_all);
    uint32_t count = atomic_load(&wasm_reservations_of_all);
    atomic_store(&wasm_reserved_of_all, WASM_PROCESS_BYTES - WASM_FIRST_ROOM);
    CHECK(holds("{ globalThis.two = [1, 2].map(() => new WebAssembly.Memory({ initial: 1 })); two.every(m => m.grow(16) === 1) }"));
    CHECK(wasm_system_is_limited() || (memory_named("two[0]")->kind == WASM_IN_RESERVATION && memory_named("two[1]")->kind == WASM_IN_BLOCK));
    CHECK(atomic_load(&wasm_reserved_of_all) <= WASM_PROCESS_BYTES);
    js("delete globalThis.two; 0");
    collect();
    drop_spares();
    atomic_store(&wasm_reserved_of_all, bytes);
    atomic_store(&wasm_reservations_of_all, WASM_PROCESS_RESERVATIONS);
    CHECK(holds("{ globalThis.one = new WebAssembly.Memory({ initial: 1 }); one.grow(16) === 1 }"));
    CHECK(memory_named("one")->kind == WASM_IN_BLOCK && atomic_load(&wasm_reservations_of_all) == WASM_PROCESS_RESERVATIONS);
    atomic_store(&wasm_reservations_of_all, count);
    js("delete globalThis.one; 0");
    collect();
}

#ifndef _WIN32
/// A limit of addresses or of data, and a system that refuses: memories are blocks or move, and every one grows.
static void refused_by_the_system(void)
{
    static const int kinds[] = { RLIMIT_AS, RLIMIT_DATA };

    helpers();
    collect();
    drop_spares();
    for (int i = 0; i < countof(kinds); i++) {
        uint64_t held = atomic_load(&wasm_reserved_of_all);
        pretended_kind = kinds[i];
        pretended_limit = (uint64_t)1 << 46;
        CHECK(holds(GROWS_ALL));
        CHECK(atomic_load(&wasm_reserved_of_all) == held && memory_named("all[0]")->kind == WASM_IN_BLOCK);
        pretended_limit = 0;
        js("delete globalThis.all; 0");
        collect();
    }

    most_mapped = 0;
    CHECK(holds(GROWS_ALL));
    CHECK(memory_named("all[0]")->kind == WASM_IN_BLOCK);
    CHECK(holds("{ const x = make(mod(sec(1, vec([type([], [I])])), sec(3, vec([[0]])), sec(5, vec([[0, 1]])), sec(7, vec([[...str('g'), 0, 0]])),"
                " sec(10, vec([body(0x41, 1, 0x40, 0)])))); x.g() === 1 }"));
    most_mapped = SIZE_MAX;
    js("delete globalThis.all; 0");
    collect();

    drop_spares();
    for (int remaps = 0; remaps < 2; remaps++) {
        js("globalThis.m = new WebAssembly.Memory({ initial: 1 }); new Uint8Array(m.buffer)[9] = 2; 0");
        no_remap = !remaps;
        refused_pages = 3 * 65536;
        CHECK(holds("m.grow(3) === 1 && new Uint8Array(m.buffer)[9] === 2 && m.buffer.byteLength === 4 * 65536"));
        refused_pages = 0;
        no_remap = false;
        CHECK(memory_named("m")->kind != WASM_IN_RESERVATION);
        CHECK(holds("m.grow(1) === 4 && new Uint8Array(m.buffer)[9] === 2"));
        js("delete globalThis.m; 0");
        collect();
        drop_spares();
    }
}

/// A move at the limit of the runtime counts the memory once, and a refused one changes nothing.
static void moving_at_the_limit_of_the_runtime(void)
{
    collect();
    for (int remaps = 0; remaps < 2; remaps++) {
        uint8_t *bytes = bytes_of("globalThis.m = new WebAssembly.Memory({ initial: 1000 }); new Uint8Array(m.buffer)[9] = 2; m.buffer");
        JS_SetMemoryLimit(rt, rt->malloc_state.malloc_size + ((size_t)10 << 20));
        CHECK(holds("fails(() => m.grow(4000)) === 'RangeError' && m.buffer.byteLength === 1000 * 65536 && new Uint8Array(m.buffer)[9] === 2"));
        CHECK(bytes_of("m.buffer") == bytes);
        size_t used = rt->malloc_state.malloc_size;
        JS_SetMemoryLimit(rt, used + 3200 * (size_t)65536);
        no_remap = !remaps;
        CHECK(holds("m.grow(3100) === 1000 && new Uint8Array(m.buffer)[9] === 2"));
        no_remap = false;
        JS_SetMemoryLimit(rt, 0);
        js("delete globalThis.m; 0");
        collect();
    }
}
#endif

/// A realm in which the host forbids code: what the stock `bun` says for `codeGeneration: { wasm: false }` of node:vm. Another realm goes on.
static void forbidden_code(void)
{
    helpers();
    js("globalThis.empty = mod(); globalThis.made = new WebAssembly.Module(empty);"
       "globalThis.said = run => { try { run(); return 'nothing'; } catch (e) { return e.name + ': ' + e.message; } }; globalThis.later = []; 0");
    JS_SetWasmCodeGeneration(ctx, false);
    CHECK(holds("said(() => new WebAssembly.Module(empty)) === \"CompileError: Wasm code generation disallowed by embedder (evaluating 'new WebAssembly.Module(empty)')\""));
    CHECK(holds("said(() => new WebAssembly.Module(1)).startsWith('CompileError') && said(() => new WebAssembly.Instance(made)).startsWith('CompileError')"));
    CHECK(holds("said(() => new WebAssembly.Instance(1)).startsWith('TypeError: first argument')"));
    CHECK(holds("WebAssembly.validate(empty) && WebAssembly.Module.exports(made).length === 0 && new WebAssembly.Memory({ initial: 1 }).buffer.byteLength === 65536"));
    js("for (const p of [WebAssembly.compile(empty), WebAssembly.compile(1), WebAssembly.instantiate(empty), WebAssembly.instantiate(made), WebAssembly.instantiate(empty, 5)])"
       " p.then(() => later.push('nothing'), e => later.push(e.name)); 0");
    jobs();
    CHECK(holds("later.join() === 'CompileError,CompileError,CompileError,CompileError,CompileError'"));
    JSContext *other = JS_NewContext(rt);
    JSValue result = JS_Eval(other, "new WebAssembly.Module(new Uint8Array([0, 0x61, 0x73, 0x6d, 1, 0, 0, 0])); 1", 73, "", JS_EVAL_TYPE_GLOBAL);
    CHECK(JS_VALUE_GET_TAG(result) == JS_TAG_INT);
    JS_FreeValue(other, result);
    JS_FreeContext(other);
    JSValue host = JS_CompileWasmModule(ctx, (const uint8_t *)"\0asm\1\0\0\0", 8);
    CHECK(!JS_IsException(host));
    JS_FreeValue(ctx, host);
    JS_SetWasmCodeGeneration(ctx, true);
    CHECK(holds("said(() => new WebAssembly.Instance(new WebAssembly.Module(empty))) === 'nothing'"));
    js("delete globalThis.empty; delete globalThis.made; delete globalThis.said; delete globalThis.later; 0");
}

/// References: values and functions of other instances live as long as something names them, and not longer.
static void references(void)
{
    char source[400];

    helpers();
    js("globalThis.table = new WebAssembly.Table({ element: 'anyfunc', initial: 4 });"
       "globalThis.one = make(mod(sec(1, vec([type([], [I])])), sec(3, vec([[0]])), sec(7, vec([[...str('f'), 0, 0]])), sec(10, vec([body(0x41, 42)])))).f;"
       "table.set(0, one); globalThis.same = table.get(0) === one; one = null; 0");
    collect();
    CHECK(holds("same && table.get(0)() === 42 && table.get(0) === table.get(0)"));
    js("globalThis.user = make(mod(sec(1, vec([type([], [I]), type([I], [FR]), type([], [])])),"
       " sec(2, vec([[...str('h'), ...str('t'), 1, FR, 0, 1], [...str('h'), ...str('clear'), 0, 2]])), sec(3, vec([[0], [1]])),"
       " sec(7, vec([[...str('call'), 0, 1], [...str('get'), 0, 2]])),"
       " sec(10, vec([body(0x41, 0, 0x41, 0, 0x25, 0, 0x10, 0, 0x26, 0, 0x41, 0, 0x11, 0, 0), body(0x20, 0, 0x25, 0)]))),"
       " { h: { t: table, clear() { table.set(0, null) } } }); 0");
    CHECK(!has_thrown(ctx));
    CHECK(holds("user.get(0) === table.get(0) && user.get(1) === null"));
    CHECK(holds("user.call() === 42 && table.get(0)() === 42"));

    js("globalThis.store = make(mod(sec(1, vec([type([], [ER]), type([I], [ER]), type([ER], [ER])])),"
       " sec(2, vec([[...str('h'), ...str('make'), 0, 0]])), sec(3, vec([[1], [2]])), sec(4, vec([[ER, 0, 3]])),"
       " sec(7, vec([[...str('many'), 0, 1], [...str('table'), 1, 0], [...str('pass'), 0, 2]])),"
       " sec(10, vec([body(0x03, 0x40, 0x41, 1, 0x10, 0, 0x26, 0, 0x20, 0, 0x41, 1, 0x6b, 0x22, 0, 0x0d, 0, 0x0b, 0x41, 1, 0x25, 0), body(0x20, 0)]))),"
       " { h: { make: () => { made++; return { made }; } } }); globalThis.made = 0; 0");
    CHECK(!has_thrown(ctx));
    CHECK(holds("[1, 'text', null, undefined, store, Symbol.iterator, 5n].every(v => store.pass(v) === v)"));
    snprintf(source, sizeof(source), "store.many(%d).made === %d && store.table.get(1).made === made && store.table.get(0) === null", ROUNDS, ROUNDS);
    CHECK(holds(source));
    CHECK(rt->wasm->values == NULL && rt->wasm->kept == NULL);
    js("delete globalThis.table; delete globalThis.user; delete globalThis.store; delete globalThis.one; 0");
}

/// What a script puts on a function is there as long as the function can be found again: through a table, a reference that code gives, an export.
static void functions_keep_what_they_have(void)
{
    helpers();
    js("globalThis.table = new WebAssembly.Table({ element: 'anyfunc', initial: 2 });"
       "globalThis.e = make(mod(sec(1, vec([type([], [I]), type([], [FR])])), sec(3, vec([[0], [1], [0]])), sec(4, vec([[FR, 0, 1]])),"
       " sec(7, vec([[...str('give'), 0, 1], [...str('t'), 1, 0], [...str('late'), 0, 2]])), sec(9, vec([[0, 0x41, 0, 0x0b, ...vec([[0]])]])),"
       " sec(10, vec([body(0x41, 1), body(0xd2, 0), body(0x41, 3)]))));"
       "e.t.get(0).tag = 1; e.late.tag = 2; table.set(0, e.late); 0");
    CHECK(!has_thrown(ctx));
    collect();
    CHECK(holds("e.t.get(0).tag === 1 && e.give().tag === 1 && e.give() === e.t.get(0)"));
    js("globalThis.e = null; 0");
    collect();
    CHECK(holds("table.get(0).tag === 2 && table.get(0)() === 3"));
    js("globalThis.e = make(mod(sec(1, vec([type([], [I]), type([], [FR])])), sec(3, vec([[0], [1]])), sec(7, vec([[...str('give'), 0, 1]])),"
       " sec(9, vec([[3, 0, ...vec([[0]])]])), sec(10, vec([body(0x41, 1), body(0xd2, 0)])))); e.give().tag = 5; 0");
    collect();
    CHECK(holds("e.give().tag === 5"));
    js("delete globalThis.table; delete globalThis.e; 0");
}

/// An import of another instance empties the table that led to it and gives back a function of that instance: the caller's reference holds it.
static void a_function_from_a_dying_instance(void)
{
    helpers();
    for (int many = 0; many < 2; many++) {
        js(many ? "globalThis.gives = [FR, I]; globalThis.wrap = f => [f, 7]; 0" : "globalThis.gives = [FR]; globalThis.wrap = f => f; 0");
        js("globalThis.table = new WebAssembly.Table({ element: 'anyfunc', initial: 2 }); globalThis.calls = 0;"
           "{ let own; own = make(mod(sec(1, vec([type([], gives), type([], [I])])), sec(2, vec([[...str('h'), ...str('f'), 0, 0]])), sec(3, vec([[1]])),"
           "  sec(7, vec([[...str('f'), 0, 0], [...str('g'), 0, 1]])), sec(10, vec([body(0x41, 42)]))),"
           "  { h: { f() { calls++; const g = own.g; own = null; table.set(0, null); return wrap(g); } } }); table.set(0, own.f); }"
           "globalThis.user = make(mod(sec(1, vec([type([], gives), type([], [I]), type([], [])])), sec(2, vec([[...str('h'), ...str('t'), 1, FR, 0, 2], [...str('h'), ...str('gc'), 0, 2]])),"
           " sec(3, vec([[1]])), sec(7, vec([[...str('run'), 0, 1]])),"
           " sec(10, vec([sized([1, 1, FR, 0x41, 0, 0x11, 0, 0, ...(gives.length > 1 ? [0x1a] : []), 0x21, 0, 0x10, 0, 0x41, 1, 0x20, 0, 0x26, 0, 0x41, 1, 0x11, 1, 0, 0x0b])]))),"
           " { h: { t: table, gc: collectNow } }); 0");
        CHECK(!has_thrown(ctx));
        CHECK(holds("user.run() === 42 && calls === 1"));
        CHECK(rt->wasm->kept == NULL);
    }
    js("delete globalThis.table; delete globalThis.user; delete globalThis.gives; delete globalThis.wrap; delete globalThis.calls; 0");
}

/// One global under two names, a table that grows one by one, a deep constant.
static void odd_modules(void)
{
    helpers();
    js("globalThis.g = new WebAssembly.Global({ value: 'i32', mutable: true }, 5); 0");
    CHECK(holds("make(mod(sec(2, vec([[...str('h'), ...str('a'), 3, I, 1], [...str('h'), ...str('b'), 3, I, 1]])), sec(7, vec([[...str('x'), 3, 0], [...str('y'), 3, 1]]))),"
                " { h: { a: g, b: g } }).y === g"));
    CHECK(holds("{ const t = new WebAssembly.Table({ element: 'externref', initial: 0 }); for (let i = 0; i < 1000; i++) t.grow(1, i);"
                " Array.from({ length: 1000 }, (_, i) => t.get(i)).every((x, i) => x === i) && t.length === 1000 }"));
    CHECK(holds("make(mod(sec(6, vec([[I, 0, ...Array(200).fill([0x41, 3]).flat(), ...Array(199).fill(0x6a), 0x0b]])), sec(7, vec([[...str('g'), 3, 0]])))).g.value === 600"));
    CHECK(holds("['CompileError', 'LinkError', 'RuntimeError'].every(n => { function F() {} F.prototype = null; return Reflect.construct(WebAssembly[n], [], F) instanceof WebAssembly[n]; })"));
    js("delete globalThis.g; 0");
    JSContext *other = JS_NewContext(rt);
    JSValue bare = JS_Eval(other, "(function F() {})", 17, "", JS_EVAL_TYPE_GLOBAL), wants;
    JS_SetPropertyStr(other, bare, "prototype", JS_NULL);
    give("bare", lk_peek(bare));
    LkValue made = js("Reflect.construct(WebAssembly.LinkError, [], bare)");
    wants = JS_Eval(other, "WebAssembly.LinkError.prototype", 31, "", JS_EVAL_TYPE_GLOBAL);
    JSValue has = JS_GetPrototype(ctx, lk_decode(made));
    CHECK(JS_VALUE_GET_TAG(wants) == JS_TAG_OBJECT && JS_VALUE_GET_PTR(has) == JS_VALUE_GET_PTR(wants));
    JS_FreeValue(ctx, has);
    JS_FreeValue(other, wants);
    JS_FreeValue(other, bare);
    JS_FreeContext(other);
    js("delete globalThis.bare; 0");
}

/// While a call runs, places are used again. The list never grows with the number of values that have come by.
static uint32_t most_values;
static JSValue watch_values(JSContext *ctx, JSValueConst this_value, int argc, JSValueConst *argv)
{
    most_values = max_uint32(most_values, rt->wasm->value_count);
    return JS_NewObject(ctx);
}

static void places_are_used_again(void)
{
    JSValue global = JS_GetGlobalObject(ctx);

    helpers();
    JS_SetPropertyStr(ctx, global, "watch", JS_NewCFunction(ctx, watch_values, "watch", 0));
    JS_FreeValue(ctx, global);
    js("make(mod(sec(1, vec([type([], [ER]), type([I], [])])), sec(2, vec([[...str('h'), ...str('make'), 0, 0]])), sec(3, vec([[1]])),"
       " sec(7, vec([[...str('many'), 0, 1]])), sec(10, vec([body(0x03, 0x40, 0x10, 0, 0x1a, 0x20, 0, 0x41, 1, 0x6b, 0x22, 0, 0x0d, 0, 0x0b)]))),"
       " { h: { make: watch } }).many(1000); 0");
    CHECK(!has_thrown(ctx));
    CHECK(most_values >= 16 && most_values <= 32);
    js("delete globalThis.watch; 0");
}

/// Rings of instances, tables, exports and closures are garbage as soon as nobody holds them.
static void garbage(void)
{
    const char *ring = "{ const t = new WebAssembly.Table({ element: 'externref', initial: 2 });"
                       " const e = make(mod(sec(1, vec([type([], [I])])), sec(2, vec([[...str('h'), ...str('f'), 0, 0]])), sec(3, vec([[0]])), sec(4, vec([[FR, 0, 2]])),"
                       " sec(5, vec([[0, 1]])), sec(6, vec([[ER, 1, 0xd0, ER, 0x0b]])),"
                       " sec(7, vec([[...str('g'), 0, 1], [...str('f'), 0, 0], [...str('t'), 1, 0], [...str('m'), 2, 0], [...str('v'), 3, 0]])),"
                       " sec(9, vec([[0, 0x41, 0, 0x0b, ...vec([[0], [1]])]])), sec(10, vec([body(0x10, 0)]))), { h: { f: () => e.m.buffer.byteLength } });"
                       " t.set(0, e); t.set(1, t); e.v.value = { e, t }; e.g() === 65536 && e.f() === 65536 }";
    int64_t before;

    helpers();
    CHECK(holds(ring));
    collect();
    before = rt->malloc_state.malloc_size;
    for (int i = 0; i < 20; i++)
        CHECK(holds(ring));
    collect();
    CHECK(rt->malloc_state.malloc_size < before + 65536);
}

/// Memory that runs out at any place is an exception and leaves nothing behind.
typedef struct Purse {
    int64_t left;
    bool has_failed;
} Purse;

/// `left` allocations work, and none after them. All do if it is negative.
static bool purse_is_empty(Purse *purse)
{
    if (purse->left == 0)
        purse->has_failed = true;
    else if (purse->left > 0)
        purse->left--;
    return purse->has_failed;
}

static void *purse_calloc(void *opaque, size_t count, size_t size) { return purse_is_empty(opaque) ? NULL : (calloc)(count, size); }
static void *purse_malloc(void *opaque, size_t size) { return purse_is_empty(opaque) ? NULL : (malloc)(size); }
static void purse_free(void *opaque, void *at) { (free)(at); }
static void *purse_realloc(void *opaque, void *at, size_t size) { return size && purse_is_empty(opaque) ? NULL : (realloc)(at, size); }

static void no_memory(void)
{
    static const char script[] =
        "{ const leb = n => { const o = []; do { let b = n & 127; n >>>= 7; if (n) b |= 128; o.push(b); } while (n); return o; };"
        "const str = s => [...leb(s.length), ...Array.from(s, c => c.charCodeAt(0))], vec = a => [...leb(a.length), ...a.flat()], sec = (id, b) => [id, ...leb(b.length), ...b];"
        "const type = (p, r) => [0x60, ...vec(p.map(x => [x])), ...vec(r.map(x => [x]))], body = (...b) => { const c = [0, ...b.flat(), 0x0b]; return [...leb(c.length), ...c]; };"
        "bytes = new Uint8Array([0, 0x61, 0x73, 0x6d, 1, 0, 0, 0, ...sec(1, vec([type([], [0x6f]), type([0x7f], [0x7e, 0x6f]), type([0x7e], [0x7e])])),"
        " ...sec(2, vec([[...str('h'), ...str('make'), 0, 0], [...str('h'), ...str('n'), 3, 0x7f, 0]])), ...sec(3, vec([[1], [2]])), ...sec(4, vec([[0x70, 0, 2], [0x6f, 0, 1]])),"
        " ...sec(5, vec([[1, 1, 4]])), ...sec(6, vec([[0x70, 0, 0xd2, 2, 0x0b], [0x6f, 1, 0xd0, 0x6f, 0x0b]])),"
        " ...sec(7, vec([[...str('f'), 0, 1], [...str('g'), 0, 2], [...str('t'), 1, 0], [...str('m'), 2, 0], [...str('v'), 3, 1]])), ...sec(9, vec([[0, 0x41, 0, 0x0b, ...vec([[1], [2]])]])),"
        " ...sec(10, vec([body(0x10, 0, 0x24, 2, 0x41, 1, 0x40, 0, 0x1a, 0x23, 2, 0x41, 1, 0xfc, 15, 1, 0x1a, 0x42, 1, 0x20, 0, 0x45, 0x04, 0x40, 0x41, 0, 0x41, 5, 0x11, 1, 0, 0x1a, 0x1a, 0x0b, 0x23, 2), body(0x20, 0)]))]); }";
    static const char run[] =
        "{ const m = new WebAssembly.Module(bytes), e = new WebAssembly.Instance(m, { h: { make: () => ({}), n: 5 } }).exports;"
        " WebAssembly.validate(bytes, { importedStringConstants: 'none', builtins: ['js-string', 'other'] }); WebAssembly.Module.exports(m); WebAssembly.Module.imports(m); e.m.buffer; e.f(1); e.g(2n ** 60n); e.t.get(0); e.v.value;"
        " try { e.f(0) } catch (error) { if (!(error instanceof WebAssembly.RuntimeError)) throw error; }"
        " WebAssembly.instantiate(bytes, { h: { make() {}, n: 1 } }); 'done' }";
    Purse purse = { .left = -1 };
    JSMallocFunctions functions = { purse_calloc, purse_malloc, purse_free, purse_realloc, js__malloc_usable_size };
    JSRuntime *poor = JS_NewRuntime2(&functions, &purse);
    JSContext *poor_ctx = JS_NewContext(poor), *job;
    int failed = 0, places = 0;

    JS_SetMaxStackSize(poor, 0);
    JSValue result = JS_Eval(poor_ctx, script, strlen(script), "bytes.js", JS_EVAL_TYPE_GLOBAL);
    CHECK(!JS_IsException(result));
    JS_FreeValue(poor_ctx, result);
#ifdef FORCE_GC_AT_MALLOC
    int step = 7;
#else
    int step = 1;
#endif
    for (int after = 0;; after += step) {
        purse = (Purse){ .left = after };
        result = JS_Eval(poor_ctx, run, strlen(run), "run.js", JS_EVAL_TYPE_GLOBAL);
        while (JS_ExecutePendingJob(poor, &job) != 0)
            ;
        purse.left = -1;
        bool has_failed = purse.has_failed;
        purse.has_failed = false;
        CHECK(has_failed || !JS_IsException(result));
        if (JS_IsException(result)) {
            JS_FreeValue(poor_ctx, JS_GetException(poor_ctx));
            failed++;
        }
        JS_FreeValue(poor_ctx, result);
        if (JS_HasException(poor_ctx))
            JS_FreeValue(poor_ctx, JS_GetException(poor_ctx));
        CHECK(!poor->wasm || poor->wasm->top == NULL);
        places++;
        if (!has_failed || places > 5000)
            break;
    }
    CHECK(failed > 20 && places < 5000);
    printf("     %d places without memory, %d of them an exception\n", places, failed);
    result = JS_Eval(poor_ctx, run, strlen(run), "run.js", JS_EVAL_TYPE_GLOBAL);
    CHECK(!has_thrown(poor_ctx));
    JS_FreeValue(poor_ctx, result);
    while (JS_ExecutePendingJob(poor, &job) != 0)
        ;
    JS_RunGC(poor);
    JS_FreeContext(poor_ctx);
    JS_FreeRuntime(poor);
}

/// One compiled module for several runtimes and threads, and a runtime that goes to another thread between two calls.

static const char take[] = "f = new WebAssembly.Instance(module, {}).exports.f; 0";

static void *errand(void *opaque)
{
    Errand *errand = opaque;
    JSRuntime *own = errand->rt ? errand->rt : JS_NewRuntime();
    JSContext *own_ctx = errand->ctx;
    static const char source[] = "f(new WebAssembly.Instance(module, {}).exports.f(20)) === 83";

    JS_UpdateStackTop(own);
    JS_SetMaxStackSize(own, 256 * 1024);
    if (!own_ctx) {
        own_ctx = JS_NewContext(own);
        JSValue global = JS_GetGlobalObject(own_ctx), module = JS_NewWasmModule(own_ctx, errand->module);
        JS_SetPropertyStr(own_ctx, global, "module", module);
        JS_FreeValue(own_ctx, JS_Eval(own_ctx, take, strlen(take), "", JS_EVAL_TYPE_GLOBAL));
        JS_FreeValue(own_ctx, global);
    }
    JSValue result = JS_Eval(own_ctx, source, strlen(source), "errand.js", JS_EVAL_TYPE_GLOBAL);
    errand->worked = JS_VALUE_GET_TAG(result) == JS_TAG_BOOL && JS_VALUE_GET_BOOL(result);
    JS_FreeValue(own_ctx, result);
    if (!errand->rt) {
        JS_FreeContext(own_ctx);
        JS_FreeRuntime(own);
    }
    return NULL;
}

static void several_threads(void)
{
    Errand errands[5] = { 0 };
    pthread_t threads[countof(errands)];

    helpers();
    LkValue object = js("new WebAssembly.Module(mod(sec(1, vec([type([I], [I])])), sec(3, vec([[0]])), sec(7, vec([[...str('f'), 0, 0]])),"
                        " sec(10, vec([body(0x20, 0, 0x41, 2, 0x6c, 0x41, 1, 0x6a)]))))");
    int64_t before = rt->malloc_state.malloc_size;
    JSWasmModule *module = JS_ShareWasmModule(ctx, lk_decode(object));
    CHECK(module && module->is_shared && module->uses == 2);
    CHECK(rt->malloc_state.malloc_size < before);
    CHECK(JS_ShareWasmModule(ctx, lk_decode(object)) == module);
    JS_FreeWasmModule(module);
    CHECK(JS_ShareWasmModule(ctx, JS_UNDEFINED) == NULL && threw("TypeError"));
    JSRuntime *traveller = JS_NewRuntime();
    JSContext *traveller_ctx = JS_NewContext(traveller);
    JSValue global = JS_GetGlobalObject(traveller_ctx);
    JS_SetPropertyStr(traveller_ctx, global, "module", JS_NewWasmModule(traveller_ctx, module));
    JS_FreeValue(traveller_ctx, global);
    JS_FreeValue(traveller_ctx, JS_Eval(traveller_ctx, take, strlen(take), "", JS_EVAL_TYPE_GLOBAL));
    for (int i = 0; i < countof(errands); i++) {
        errands[i].module = module;
        if (i == 0)
            errands[i].rt = traveller, errands[i].ctx = traveller_ctx;
        pthread_create(&threads[i], NULL, errand, &errands[i]);
    }
    for (int i = 0; i < countof(errands); i++) {
        pthread_join(threads[i], NULL);
        CHECK(errands[i].worked);
    }
    JS_UpdateStackTop(traveller);
    CHECK(JS_VALUE_GET_INT(JS_Eval(traveller_ctx, "f(3)", 4, "", JS_EVAL_TYPE_GLOBAL)) == 7);
    JS_FreeContext(traveller_ctx);
    JS_FreeRuntime(traveller);
    CHECK(module->uses == 2);
    JS_FreeWasmModule(module);

    LkValue used = js("globalThis.used = new WebAssembly.Module(mod(sec(1, vec([type([], [])])), sec(3, vec([[0]])), sec(7, vec([[...str('f'), 0, 0]])), sec(10, vec([body()]))))");
    js("globalThis.instance = new WebAssembly.Instance(used); 0");
    module = JS_ShareWasmModule(ctx, lk_decode(used));
    CHECK(module && module->uses == 1);
    JS_FreeWasmModule(module);
    js("delete globalThis.used; delete globalThis.instance; 0");
    CHECK(JS_IsException(JS_CompileWasmModule(ctx, (const uint8_t *)"\0asm\2\0\0\0", 8)) && threw("CompileError"));
}

/// A frame of many slots, jumps that are too far for one field, and numbers that need a second word.
static void large_functions(void)
{
    helpers();
    CHECK(holds("{ const locals = 40000, code = [...vec([[...leb(locals), I]]), 0x20, 0, 0x21, ...leb(locals), 0x20, ...leb(locals), 0x41, 1, 0x6a, 0x0b];"
                " make(mod(sec(1, vec([type([I], [I])])), sec(3, vec([[0]])), sec(7, vec([[...str('f'), 0, 0]])), sec(10, vec([[...leb(code.length), ...code]])))).f(5) === 6 }"));
    CHECK(holds("{ const work = Array.from({ length: 35000 }, () => [0x20, 0, 0x41, 1, 0x6a, 0x21, 0]).flat();"
                " const f = make(mod(sec(1, vec([type([I, I], [I])])), sec(3, vec([[0]])), sec(7, vec([[...str('f'), 0, 0]])),"
                " sec(10, vec([body(0x03, 0x40, 0x20, 1, 0x41, 3, 0x4e, 0x04, 0x40, ...work, 0x0b, 0x20, 1, 0x41, 1, 0x6b, 0x22, 1, 0x41, 0, 0x4a, 0x0d, 0, 0x0b, 0x20, 0)])))).f;"
                " f(0, 1) === 0 && f(0, 4) === 70000 && f(7, 2) === 7 }"));
    CHECK(holds("{ const f = make(mod(sec(1, vec([type([I], [L])])), sec(3, vec([[0]])), sec(5, vec([[0, 2]])), sec(7, vec([[...str('f'), 0, 0]])),"
                " sec(10, vec([body(0x20, 0, 0x42, 0xef, 0xfd, 0xb6, 0xf5, 0x0d, 0x37, 3, ...leb(70000), 0x41, ...[0xf0, 0xa2, 0x04], 0x29, 3, 0)])))).f;"
                " f(0) === 0xdeadbeefn && f(0) === f(0) && fails(() => f(65536)) === 'RuntimeError' && fails(() => f(-1)) === 'RuntimeError' }"));
}

RUN_TESTS({ "the interface", interface_lines },
#ifndef FORCE_GC_AT_MALLOC
          { "vectors", vectors },
#endif
          { "random modules", random_modules }, { "nothing is remembered", nothing_is_remembered }, { "given constants", given_constants }, { "strings as constants", strings_as_constants }, { "blocks behind a jump", blocks_behind_a_jump }, { "compiled programs", compiled_programs }, { "stopping", stopping }, { "costly modules", costly_modules }, { "jumps with values", jumps_with_values }, { "shared while asked", shared_while_asked }, { "a memory grows by an imported function under a loop", grown_by_an_import_under_a_loop }, { "getter for the name", getter_for_the_name },
          { "endless iterations", endless_iterations },
          { "deep recursion", deep_recursion }, { "buffers", buffers }, { "growing under native code", growing_under_native_code }, { "whose buffer", whose_buffer }, { "nobody's buffer", nobodys_buffer }, { "bytes go with the last buffer", bytes_go_with_the_last_buffer }, { "a memory never moves", a_memory_never_moves },
          { "a stale address", a_stale_address }, { "growing costs what is touched", growing_costs_what_is_touched }, { "reused addresses are clear", reused_addresses_are_clear },
{ "moves when the reservation is used up", moves_when_the_reservation_is_used_up }, { "held bytes stay when the memory moves", held_bytes_stay_when_the_memory_moves },
          { "shares of a runtime", shares_of_a_runtime }, { "bounds of the process", bounds_of_the_process },
#ifndef _WIN32
          { "refused by the system", refused_by_the_system }, { "moving at the limit of the runtime", moving_at_the_limit_of_the_runtime },
#endif
          { "forbidden code", forbidden_code }, { "references", references }, { "functions keep what they have", functions_keep_what_they_have }, { "a function from a dying instance", a_function_from_a_dying_instance }, { "odd modules", odd_modules },
          { "places are used again", places_are_used_again },
          { "garbage", garbage }, { "no memory", no_memory }, { "several threads", several_threads }, { "large functions", large_functions })
