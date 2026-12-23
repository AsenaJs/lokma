#ifdef LOKMA_JIT
enum { SMALL, LARGE, ENGINE, OTHER, WAYS };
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
        JSValue ran = JS_Eval(realm, calls, strlen(calls), "calls.js", JS_EVAL_TYPE_GLOBAL);
        JSValue global = JS_GetGlobalObject(realm), seen = JS_GetPropertyStr(realm, global, "seen");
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
    }
    translate_after(1);
}

#ifdef LOKMA_JIT
/// Runs `work` a hundred times from machine code, after it has been translated, and says how often a way was taken.
static unsigned takes(int way, const char *work)
{
    char source[1024];
    translate_after(1);
    snprintf(source, sizeof(source), "globalThis.run = (() => { 'use strict'; %s; return n => { while (n--) once(n); }; })(); run(3); undefined", work);
    js(source);
    unsigned before = taken[way];
    js("run(100); undefined");
    CHECK(!JS_HasException(ctx));
    return taken[way] - before;
}

/// Frames of 16 KB until the stack ends, each time from a little further down. The program has more stack than the engine may use, so a frame
/// that begins above the limit and ends below it would not crash here.
static void a_large_frame_stays_on_the_stack(void)
{
    size_t size = rt->stack_size;
    translate_after(1);
    js("globalThis.deep = new Function('const f = n => { let ' + Array.from({ length: 1000 }, (_, i) => 'p' + i + ' = n').join() + '; return f(n + 1) + p999; }; return f')(); undefined");
    for (int i = 0; i < 9; i++) {
        JS_SetMaxStackSize(rt, (512 << 10) + i * 2048);
        deepest = UINTPTR_MAX;
        unsigned before = taken[LARGE];
        CHECK(holds("(() => { try { deep(0); } catch (error) { return true; } })()"));
        CHECK(taken[LARGE] > before + 10);
        CHECK(deepest + 4096 >= rt->stack_limit);
    }
    JS_SetMaxStackSize(rt, size);
    js("delete globalThis.deep");
}

/// A short way that nobody takes is a mistake that no result shows.
static void each_call_takes_its_way(void)
{
    CHECK(takes(SMALL, "const once = n => n") >= 100);
    CHECK(takes(SMALL, "const o = { m(a, b) { return a; } }, once = n => o.m(n)") >= 200);
    CHECK(takes(LARGE, "const once = n => { let a = n; return n < 0 ? () => a : 0; }") >= 100);
    CHECK(takes(LARGE, "const once = n => { let a, b, c, d, e, f, g, h, i, j, k, l, m, o, p; return n; }") >= 100);
    CHECK(takes(ENGINE, "const once = n => Math.imul(n, 2)") >= 100);
    CHECK(takes(OTHER, "const once = n => Math.imul(n, 2)") == 0);
    CHECK(takes(OTHER, "const f = a => a, once = n => f(n, n)") >= 100);
    CHECK(takes(OTHER, "const f = (a => a).bind(null), once = n => f(n)") >= 100);
    js("delete globalThis.run");
}
#endif

RUN_TESTS(
#ifdef LOKMA_JIT
    { "a large frame stays on the stack", a_large_frame_stays_on_the_stack },
    { "each call takes its way", each_call_takes_its_way },
#endif
    { "every call is right", every_call_is_right })
