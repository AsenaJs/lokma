#ifdef LOKMA_JIT
enum { SMALL, LARGE, ENGINE, OTHER, ANSWER, LOOKED, SPREAD, COMPARED, PRIVATE, WAYS };
static unsigned taken[WAYS];
#define T2_TAKES(way) (taken[way]++, note_stack())

#include <stdint.h>

/// The deepest end of the stack that a way into a function has seen.
static uintptr_t deepest = UINTPTR_MAX;

static inline __attribute__((always_inline)) void note_stack(void)
{
    uintptr_t end;
#ifdef __x86_64__
    __asm__("movq %%rsp, %0" : "=r"(end));
#else
    __asm__("mov %0, sp" : "=r"(end));
#endif
    if (end < deepest)
        deepest = end;
}
#endif
#include "harness.h"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static const char calls[] = {
#embed "jit/calls.js"
    , 0
};

/// Translates what is made from now on after so many calls, or never.
static void translate_after(uint32_t calls)
{
#ifdef LOKMA_JIT
    t2_enabled = calls != 0;
    t2_calls_before = calls ? calls : 1;
#endif
}

static JSContext *another;

static JSValue in_another_realm(JSContext *realm, JSValueConst this_val, int argc, JSValueConst *argv)
{
    size_t size;
    const char *source = JS_ToCStringLen(realm, &size, argv[0]);
    JSValue value = JS_Eval(another, source, size, "another.js", JS_EVAL_TYPE_GLOBAL);
    JS_FreeCString(realm, source);
    return value;
}

static void every_call_is_right(void)
{
#ifdef LOKMA_JIT
    static const uint32_t settings[] = { 0, 1, 2, 40 };
#else
    static const uint32_t settings[] = { 0 };
#endif
    for (size_t i = 0; i < countof(settings); i++) {
        translate_after(settings[i]);
        JSContext *realm = JS_NewContext(rt);
        static const char before[] = "globalThis.seen = ''; globalThis.console = { log: text => { seen += text; } }; undefined";
        JS_FreeValue(realm, JS_Eval(realm, before, strlen(before), "before.js", JS_EVAL_TYPE_GLOBAL));
        JSValue global = JS_GetGlobalObject(realm);
        another = JS_NewContext(rt);
        JS_SetPropertyStr(realm, global, "inAnotherRealm", JS_NewCFunction(realm, in_another_realm, "inAnotherRealm", 1));
        JSValue ran = JS_Eval(realm, calls, strlen(calls), "calls.js", JS_EVAL_TYPE_GLOBAL);
        jobs();
        JSValue seen = JS_GetPropertyStr(realm, global, "seen");
        const char *text = JS_ToCString(realm, JS_IsException(ran) ? JS_GetException(realm) : seen);
        bool is_right = text && !strcmp(text, "every call is right");
        CHECK(is_right);
        if (!is_right)
            printf("     translated after %u calls:\n%s\n", settings[i], text ? text : "?");
        JS_FreeCString(realm, text);
        JS_FreeValue(realm, seen);
        JS_FreeValue(realm, global);
        JS_FreeValue(realm, ran);
        JS_FreeContext(realm);
        JS_FreeContext(another);
    }
    translate_after(1);
}

/// One value lies at two places of a call and nobody else holds it: it dies with the call, not at the next collection.
static void what_only_the_call_holds_dies(void)
{
    static const char *const works[] = {
        "let o; const give = () => { const last = o; o = undefined; return last; };"
        "const once = () => { o = { getPrototypeOf: Object.getPrototypeOf }; const seen = new WeakRef(o); o.getPrototypeOf(give()); return !seen.deref(); };"
        "for (let i = 0; i < 50; i++) once(); return once();",
        "let last = false; const seen = new WeakRef(Object.getPrototypeOf), give = () => { const f = Object.getPrototypeOf; if (last) delete Object.getPrototypeOf; return f; };"
        "const once = () => Object.getPrototypeOf(give()) === Function.prototype; for (let i = 0; i < 50; i++) once(); last = true; return once() && !seen.deref();",
        "let last = false; const seen = new WeakRef(Object.prototype.hasOwnProperty), give = () => { const f = Object.prototype.hasOwnProperty; if (last) delete Object.prototype.hasOwnProperty; return f; };"
        "const once = () => Object.prototype.hasOwnProperty.call(give(), 'name'); for (let i = 0; i < 50; i++) once(); last = true; return once() && !seen.deref();",
    };
    for (size_t i = 0; i < countof(works) * 2; i++) {
        char source[1024];
        translate_after(i % 2);
        JSContext *realm = JS_NewContext(rt);
        snprintf(source, sizeof(source), "(() => { 'use strict'; %s })()", works[i / 2]);
        JSValue is_right = JS_Eval(realm, source, strlen(source), "dies.js", JS_EVAL_TYPE_GLOBAL);
        CHECK(JS_VALUE_GET_TAG(is_right) == JS_TAG_BOOL && JS_VALUE_GET_BOOL(is_right));
        JS_FreeValue(realm, is_right);
        JS_FreeContext(realm);
    }
    translate_after(1);
}

#ifdef LOKMA_JIT
/// Each ten thousandth call goes the usual way and asks whether to stop. None of these hundred does, whatever ran before.
static void run_a_hundred(void)
{
    ctx->interrupt_counter = JS_INTERRUPT_COUNTER_INIT;
    js("run(100); undefined");
}

/// The ways that are counted are those of the first JIT, and a call that it puts into its caller takes none. Where the second compiler is on the same work runs
/// there as well, and has to answer what the interpreter answers. `answers` runs so often that it is compiled itself, with the work in it.
static void run_in_the_second(const char *source)
{
    if (!J2_IS_ON)
        return;
    for (int second = 0; second < 2; second++) {
        translate_after(second);
        j2_is_on = t2_makes_second = second;
        js(source);
        for (int i = 0; i < 4; i++)
            run_a_hundred();
        js("for (let i = 0; i < 40; i++) answers(); undefined");
        CHECK(!JS_HasException(ctx));
        if (!second)
            js("globalThis.wanted = answers(); undefined");
    }
    CHECK(holds("wanted.length > 9 && answers() === wanted"));
    j2_is_on = t2_makes_second = false;
    js("delete globalThis.wanted; undefined");
    js(source);
    run_a_hundred();
}

/// Runs `work` a hundred times from machine code, after it has been translated, and says how often a way was taken.
static unsigned takes(int way, const char *work)
{
    char source[2048];
    translate_after(1);
    snprintf(source, sizeof(source), "[globalThis.run, globalThis.answers] = (() => { 'use strict'; %s; return [n => { while (n--) once(n); }, () => {"
             "let text = ''; for (let n = 0; n < 10; n++) { const v = once(n); text += (typeof v === 'object' ? JSON.stringify(v) : String(v)) + ';'; } return text; }]; })(); run(3); undefined", work);
    js(source);
    unsigned before = taken[way];
    run_a_hundred();
    CHECK(!JS_HasException(ctx));
    const unsigned count = taken[way] - before;
    run_in_the_second(source);
    return count;
}

/// Frames of 16 KB until the stack ends, each time from a little further down. The program has more stack than the engine may use, so a frame
/// that begins above the limit and ends below it would not crash here.
static void frames_stay_on_the_stack(bool in_the_second)
{
    size_t size = rt->stack_size;
    j2_is_on = in_the_second;
    translate_after(1);
    js("globalThis.deep = new Function('const f = n => { let ' + Array.from({ length: 1000 }, (_, i) => 'p' + i + ' = n').join() + '; return f(n + 1) + p999; }; return f')(); undefined");
    for (int i = 0; i < 9; i++) {
        JS_SetMaxStackSize(rt, (512 << 10) + i * 2048);
        deepest = UINTPTR_MAX;
        unsigned before = taken[LARGE];
        CHECK(holds("(() => { try { deep(0); } catch (error) { return true; } })()"));
        CHECK(taken[LARGE] > before + 10 || in_the_second);
        CHECK(deepest + 4096 >= rt->stack_limit);
    }
    JS_SetMaxStackSize(rt, size);
    js("delete globalThis.deep");
    j2_is_on = J2_IS_ON;
}

/// The way that is counted belongs to the first JIT. Where the second compiler is on its frames have to stay above the limit as well.
static void a_large_frame_stays_on_the_stack(void)
{
    frames_stay_on_the_stack(false);
    if (J2_IS_ON)
        frames_stay_on_the_stack(true);
}

/// A short way that nobody takes is a mistake that no result shows.
static void each_call_takes_its_way(void)
{
    static const char *const private[] = {
        "class C { #x = 1; static get(o) { return o.#x; } } const o = new C, once = n => C.get(o)",
        "class C { #x = 1; static get(o) { return o.#x; } } const all = [new C, Object.assign(new C, { a: 1 })], once = n => C.get(all[n % 2])",
        "class C { #x = 1; put(v) { this.#x = v; return this.#x; } } const o = new C, once = n => o.put(n)",
        "class C { #x = []; #y; constructor(y) { this.#y = y; } get() { return this.#x.length + this.#y; } } const once = n => new C(n).get()",
        "class C { #x = 1; #m(n) { return n + this.#x; } m(n) { return this.#m(n); } } const o = new C, once = n => o.m(n)",
        "class C { #x = 1; #m(n) { return n + this.#x; } m(n) { return this.#m(n); } } const once = n => new C().m(n)",
        "class C { #x = 1; get #g() { return this.#x; } g() { return this.#g; } } const o = new C, once = n => o.g()",
        "class C { #x; static has(o) { return #x in o; } } const all = [new C, {}], once = n => C.has(all[n % 2])",
        "class C { static #x = 1; static get() { return ++C.#x; } } const once = n => C.get() > 1",
    };
    if (J2_IS_ON)
        j2_is_on = t2_makes_second = false;
    for (size_t i = 0; i < countof(private); i++)
        CHECK(takes(PRIVATE, private[i]) <= 4);
    CHECK(takes(SMALL, "const once = n => n") >= 100);
    CHECK(takes(SMALL, "const o = { m(a, b) { return a; } }, once = n => o.m(n)") >= 200);
    CHECK(takes(LARGE, "const once = n => { let a = n; return n < 0 ? () => a : 0; }") >= 100);
    CHECK(takes(LARGE, "const once = n => { let a, b, c, d, e, f, g, h, i, j, k, l, m, o, p; return n; }") >= 100);
    CHECK(takes(ENGINE, "const once = n => Math.imul(n, 2)") >= 100);
    CHECK(takes(OTHER, "const once = n => Math.imul(n, 2)") == 0);
    CHECK(takes(OTHER, "const f = a => a, once = n => f(n, n)") >= 100);
    CHECK(takes(OTHER, "const f = (a => a).bind(null), once = n => f(n)") >= 100);
    CHECK(takes(ANSWER, "const o = {}, { getPrototypeOf: of } = Object, r = { of }, once = n => r.of(o)") == 0);
    static const char *const answered[] = {
        "const o = {}, once = n => Object.getPrototypeOf(o)",
        "const o = { a: 1 }, once = n => { if (!Object.prototype.hasOwnProperty.call(o, 'a')) throw 1; }",
        "const o = { a: 1 }, k = Symbol(), once = n => { if (Object.prototype.hasOwnProperty.call(o, k)) throw 1; }",
        "const names = ['one', 'two'], once = n => { if (names[n % 2] === names[(n + 1) % 2]) throw 1; }",
        "const names = ['one', 'two'], once = n => { if (names[n % 2] !== names[n % 2]) throw 1; }",
        "const list = [{}, []], once = n => { if (list[n % 2] === list[(n + 1) % 2]) throw 1; }",
        "const marks = [Symbol(), Symbol()], once = n => { if (marks[n % 2] === marks[(n + 1) % 2]) throw 1; }",
        "const none = [undefined, null], one = [{}], once = n => { if (none[n % 2] === one[0]) throw 1; }",
        "const names = ['one', 'two'], same = (a, b) => a === b, once = n => { if (same(names[0], names[1])) throw 1; }",
    };
    for (size_t i = 0; i < countof(answered); i++) {
        unsigned before[WAYS];
        takes(ANSWER, answered[i]);
        memcpy(before, taken, sizeof(before));
        run_a_hundred();
        CHECK(!JS_HasException(ctx) && taken[SMALL] >= before[SMALL] + 100);
        CHECK(taken[ANSWER] == before[ANSWER] && taken[ENGINE] == before[ENGINE] && taken[OTHER] == before[OTHER] && taken[COMPARED] == before[COMPARED]);
    }
    CHECK(takes(COMPARED, "const of = ['one', {}], once = n => { if (of[0] === of[1]) throw 1; }") >= 100);
    static const char *const no_number[] = { "undefined", "null", "true", "false", "'one'", "{}", "Symbol()", "1n" };
    for (size_t i = 0; i < countof(no_number); i++) {
        char work[256];
        snprintf(work, sizeof(work), "const v = %s, any = x => { if (x === 1 || x === 2 || x === 3) return 1; }, none = x => { if (x !== 1 && x !== 2) return 1; }, once = n => { if (any(v) || !none(v)) throw 1; }", no_number[i]);
        CHECK(takes(COMPARED, work) == 0);
        snprintf(work, sizeof(work), "const v = %s, any = x => x === 1 || x === 2 || x === 3, none = x => x !== 1 && x !== 2 && x !== 3, once = n => { if (any(v) || !none(v)) throw 1; }", no_number[i]);
        CHECK(takes(COMPARED, work) <= (i < 2 ? 0 : 200));
        snprintf(work, sizeof(work), "const l = [%s], once = n => { if (l[0] === 1 || l[0] === 2 || !(l[0] !== 3)) throw 1; }", no_number[i]);
        CHECK(i >= 4 || takes(COMPARED, work) == 0);
    }
    CHECK(takes(COMPARED, "const v = 1.5, any = x => x === 1 || x === 2 || x === 3, once = n => { if (any(v)) throw 1; }") >= 300);
    CHECK(takes(ANSWER, "const o = {}, once = n => Array.isArray(o)") >= 100);
    CHECK(takes(ANSWER, "const once = n => { const l = [1]; l.push(2); l.push(3); l.push(4); }") >= 300);
    CHECK(takes(ANSWER, "const p = new Proxy({}, {}), once = n => Object.getPrototypeOf(p)") == 0);
    CHECK(takes(LOOKED, "const o = { is(a, t) { let p = a; while (p) { p = Object.getPrototypeOf(p); if (p === t) return true; } return a instanceof t; } }, l = [], once = n => o.is(l, Array)") >= 80);
    CHECK(takes(LOOKED, "const o = { is(a) { a.x = 1; return 'x' in a; } }, l = {}, once = n => o.is(l)") == 0);
    CHECK(takes(SPREAD, "const l = [1, 2], once = n => { const to = []; to.push(...l); to.push(...to); }") >= 200);
    CHECK(takes(SPREAD, "const o = { l: [] }, to = [], once = n => to.push(...o.l)") >= 100);
    CHECK(takes(SPREAD, "const l = new Set([1]), once = n => { const to = []; to.push(...l); }") == 0);
    static const char *const of_text[] = { "s.indexOf('b')", "s.indexOf('b', 1)", "s.includes('bc')", "s.startsWith('a')", "s.endsWith('c', 2)", "s.charCodeAt(1)", "s.charAt(9)", "s.at(-1)", "s.slice(1)", "s.slice(-2, -1)" };
    static const char *const not_of_text[] = { "s.indexOf(1)", "s.indexOf('b', 1.5)", "s.includes('b', undefined)", "s.startsWith('a', '0')", "s.lastIndexOf('b')", "s.charCodeAt('1')", "s.slice()", "s.slice(1, 2, 3)", "s.trim()", "pieces.indexOf('b')", "boxed.at(1)" };
    for (size_t i = 0; i < countof(of_text) + countof(not_of_text); i++) {
        char work[256];
        bool is_answered = i < countof(of_text);
        snprintf(work, sizeof(work), "let pieces = 'abc'.repeat(4000); pieces += pieces; const s = 'abc', boxed = new String(s), once = n => %s", is_answered ? of_text[i] : not_of_text[i - countof(of_text)]);
        CHECK(is_answered == (takes(ANSWER, work) >= 100));
    }
    js("delete globalThis.run; delete globalThis.answers");
    j2_is_on = J2_IS_ON;
    t2_makes_second = true;
}

static JSValue says_seven(JSContext *realm, JSValueConst this_val, int argc, JSValueConst *argv)
{
    return js_int32(7);
}

static JSValue says_seven_with_magic(JSContext *realm, JSValueConst this_val, int argc, JSValueConst *argv, int magic)
{
    return js_int32(7);
}

/// vm.c puts another function into an object that the engine made. The short answer must not come from the one before.
static void a_function_that_is_replaced(void)
{
    static const char *const calls_of[] = { "'ab'.indexOf('b')", "'ab'.startsWith('b')", "'ab'.slice(1)", "[1].push(...[1].slice())", "Object.getPrototypeOf({})", "Array.isArray([])", "[1].push(2)", "Object.prototype.hasOwnProperty.call({ a: 1 }, 'a')" };
    static const char *const objects[] = { "String.prototype.indexOf", "String.prototype.startsWith", "String.prototype.slice", "Array.prototype.push", "Object.getPrototypeOf", "Array.isArray", "Array.prototype.push", "Function.prototype.call" };
    translate_after(1);
    for (size_t i = 0; i < countof(objects); i++) {
        char source[256];
        snprintf(source, sizeof(source), "globalThis.asks = () => { let last; for (let i = 0; i < 50; i++) last = %s; return last; }; asks(); undefined", calls_of[i]);
        js(source);
        JSValue object = JS_Eval(ctx, objects[i], strlen(objects[i]), "object.js", JS_EVAL_TYPE_GLOBAL);
        JSObject *p = JS_VALUE_GET_OBJ(object);
        JSCFunction *before = p->u.cfunc.c_function.generic;
        CHECK(p->u.cfunc.t2_answer != 0);
        js_replace_c_function(rt, object, p->u.cfunc.cproto == JS_CFUNC_generic ? says_seven : (JSCFunction *)says_seven_with_magic);
        CHECK(p->u.cfunc.t2_answer == 0);
        bool is_new = holds("asks() === 7");
        js_replace_c_function(rt, object, before);
        CHECK(is_new && holds("asks() !== 7"));
        JS_FreeValue(ctx, object);
    }
    js("delete globalThis.asks");
}

/// A new text finds no memory, at the call and in the function itself: an error, or `null` if there is no room for one, and nothing is lost or
/// let go twice.
static void a_text_without_memory(void)
{
    static const char *const cuts[] = { "kept.slice(from, from + 900)", "String.prototype.slice.call(kept, from, from + 900)" };
    static const char fill[] = "for (let i = 0; i < 5000; i++) held[i] = cut(i % 50);";
    translate_after(1);
    js("globalThis.held = new Array(5000).fill(0); globalThis.kept = 'abc'.repeat(400).split('').join(''); undefined");
    for (size_t i = 0; i < countof(cuts); i++) {
        char source[256];
        snprintf(source, sizeof(source), "globalThis.cut = from => %s; for (let i = 0; i < 50; i++) cut(i); undefined", cuts[i]);
        js(source);
        JS_SetMemoryLimit(rt, rt->malloc_state.malloc_size + 200 * 1024);
        JSValue filled = JS_Eval(ctx, fill, strlen(fill), "fill.js", JS_EVAL_TYPE_GLOBAL);
        JS_SetMemoryLimit(rt, 0);
        CHECK(JS_IsException(filled));
        JSValue error = JS_GetException(ctx);
        const char *told = JS_ToCString(ctx, error);
        CHECK(JS_IsNull(error) || (told && strstr(told, "ut of memory")));
        JS_FreeCString(ctx, told);
        JS_FreeValue(ctx, error);
        CHECK(holds("held[0].length === 900 && held[4999] === 0"));
        js("held.fill(0); undefined");
        CHECK(holds("cut(1).length === 900"));
    }
    js("delete globalThis.held; delete globalThis.kept; delete globalThis.cut");
}
#endif

RUN_TESTS(
#ifdef LOKMA_JIT
    { "a large frame stays on the stack", a_large_frame_stays_on_the_stack },
    { "each call takes its way", each_call_takes_its_way },
    { "a function that is replaced", a_function_that_is_replaced },
    { "a text without memory", a_text_without_memory },
#endif
    { "every call is right", every_call_is_right },
    { "what only the call holds dies", what_only_the_call_holds_dies })
