#include "harness.h"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static JSClassID mark_class;
static int alive;

static void mark_finalizer(JSRuntime *of, JSValueConst value)
{
    alive--;
}

/// `mark()`: an object of the host that is counted for as long as it lives.
static JSValue new_mark(JSContext *of, JSValueConst self, int argc, JSValueConst *argv)
{
    JSValue made = JS_NewObjectProtoClass(of, JS_NULL, mark_class);

    alive += !JS_IsException(made);
    return made;
}

static JSValue say_alive(JSContext *of, JSValueConst self, int argc, JSValueConst *argv)
{
    return JS_NewInt32(of, alive);
}

static void prepare(void)
{
    JSValue global = JS_GetGlobalObject(ctx);
    JS_NewClassID(rt, &mark_class);
    JS_NewClass(rt, mark_class, &(JSClassDef){ .class_name = "Mark", .finalizer = mark_finalizer });
    JS_SetPropertyStr(ctx, global, "mark", JS_NewCFunction(ctx, new_mark, "mark", 0));
    JS_SetPropertyStr(ctx, global, "alive", JS_NewCFunction(ctx, say_alive, "alive", 0));
    JS_FreeValue(ctx, global);
    JS_RunGC(rt);
    JS_SetGCThreshold(rt, SIZE_MAX);
}

typedef struct Case {
    const char *name, *make, *later;
} Case;

/// Functions of a call that refer to each other. Nothing of the call can be reached afterwards, so all of it has died at the return, without a collection.
static const Case dying[] = {
    { "two that call each other", "n => { const m = mark(); function a(d) { return d ? b(d - 1) : m && n; } function b(d) { return d ? a(d - 1) : m && n; } return a(3) === n; }" },
    { "arrows in variables", "n => { const m = mark(); const a = d => d ? b(d - 1) : m && n, b = d => d ? a(d - 1) : n; return b(4) === n; }" },
    { "one that calls itself", "n => { const m = mark(); function a(d) { return d ? a(d - 1) : m && n; } return a(3) === n; }" },
    { "nobody was called", "n => { const m = mark(); function a() { return b() + m; } function b() { return a(); } return true; }" },
    { "an argument is captured", "n => (function (m, k) { function a() { return b() === k && !!m; } function b() { return a.length + k; } return a(); })(mark(), n)" },
    { "more arguments than parameters", "n => (function (m) { function a() { return b; } function b() { return a && m; } return !!a()(); })(mark(), n, n)" },
    { "fewer arguments than parameters", "n => (function (m, x, y) { function a() { return b; } function b() { return a && m && x === undefined; } return a()(); })(mark())" },
    { "two variables for one function", "n => { const m = mark(); let a = () => m && b, b = a; const c = b; return c() === a; }" },
    { "a function with properties", "n => { const m = mark(); function a() { return b; } function b() { return a && m; } a.x = [m, { m }]; return !!a()(); }" },
    { "an error that is caught", "n => { const m = mark(); function a() { if (m) throw new Error(b.name); } function b() { return a; } try { a(); } catch (error) { return error.message === 'b'; } }" },
    { "functions in functions", "n => { const m = mark(); function a() { const k = mark(); function c() { return b() && k && d.name; } function d() { return c; } return c() === 'd'; } function b() { return a && m; } return a(); }" },
    { "a constructor", "n => { class A { constructor() { const m = mark(); const a = () => b, b = () => a && m; this.v = !!a()(); } } return new A().v; }" },
    { "one that another call of the same function has made", "n => { const make = (k, given) => { const m = mark(); function a() { return b() + k; } function b() { return m && a && given ? 1 : 0; } return k ? make(0, a) : a() + given(); }; return make(n) === n + 1; }" },
    { "a loop", "n => { const m = mark(); let s = 0; const a = i => i ? b(i) : m && 1, b = i => a(i - 1); for (let i = 0; i < 5; i++) s += a(i); return s === 5; }" },
};

/// The same, but something of the call is let out in one way. All of it lives, and works as long as it is held. Then a collection finds it.
static const Case kept[] = {
    { "it is the result", "n => { const m = mark(); function a() { return b; } function b() { return a && m && n; } return a; }", "f()() === n" },
    { "in a list", "n => { const m = mark(); function a() { return b; } function b() { return a && m && n; } return [n, [b]]; }", "f[1][0]() === n" },
    { "as a method", "n => { const m = mark(); function a() { return this.k + b(); } function b() { return a && m && n; } return { a, k: 1 }; }", "f.a() === n + 1" },
    { "as a getter", "n => { const m = mark(); function a() { return b(); } function b() { return a && m && n; } return { get v() { return a(); } }; }", "f.v === n" },
    { "bound", "n => { const m = mark(); function a(x) { return b() + x; } function b() { return a && m && n; } return a.bind(null, 1); }", "f() === n + 1" },
    { "by its prototype", "n => { const m = mark(); function A() { this.v = b(); } function b() { return A && m && n; } return new A(); }", "f.v === n && new f.constructor().v === n" },
    { "as the prototype of an object", "n => { const m = mark(); function a() { return b(); } function b() { return a && m && n; } return Object.create(a); }", "Object.getPrototypeOf(f)() === n" },
    { "by a third one", "n => { const m = mark(); function a() { return b; } function b() { return c; } function c() { return a && m && n; } return () => a; }", "f()()()() === n" },
    { "by `arguments`", "n => (function (x) { const m = mark(); function a() { return b; } function b() { return a && m && x; } arguments[1] = a; return arguments; })(n, 0)", "f[1]()() === n && f[0] === n" },
    { "one that shares a variable", "n => { const m = mark(); let k = [n]; function a() { return b() + k[0]; } function b() { return k.length; } function c() { return m && k[0]; } a(); return c; }", "f() === n" },
    { "a generator that stands", "n => { const m = mark(); function *a() { yield n; yield b(); } function b() { return a && m && n; } const it = a(); it.next(); return it; }", "f.next().value === n" },
    { "a function from outside in a variable", "n => { const m = mark(), out = () => m && n; return (g => { function a() { return b() === n && g; } function b() { return a && g(); } return a(); })(out); }", "f() === n" },
    { "it is thrown", "n => { try { (() => { const m = mark(); function a() { return b(); } function b() { return a && m && n; } throw a; })(); } catch (thrown) { return thrown; } }", "f() === n" },
};

static void what_nobody_holds_dies_at_the_return(void)
{
    static char code[4096];
    prepare();
    for (size_t i = 0; i < countof(dying); i++) {
        snprintf(code, sizeof code, "(() => { const make = %s, before = alive(); let right = true; for (let n = 1; n < 60; n++) right &&= make(n) === true && alive() === before; return right; })()", dying[i].make);
        bool is_right = holds(code);
        CHECK(is_right);
        if (!is_right)
            printf("     %s\n", dying[i].name);
        JS_RunGC(rt);
        CHECK(alive == 0);
    }
}

/// More functions or variables than are asked for: the collector takes them, as before.
static void too_many_wait(void)
{
    prepare();
    js("globalThis.many = Function('mark', 'n', 'const m = mark(); ' + Array.from({ length: 120 }, (_, i) => `function f${i}() { return n > 0 ? f${(i + 1) % 120} : m; }`).join(' ') + Array.from({ length: 120 }, (_, i) => ` f${i}();`).join('') + ' return typeof f0();'); undefined");
    CHECK(holds("(() => { for (let n = 1; n < 60; n++) if (many(mark, n) !== 'function') return false; return true; })()"));
#ifndef FORCE_GC_AT_MALLOC
    CHECK(alive == 59);
#endif
    js("delete globalThis.many; undefined");
    JS_RunGC(rt);
    CHECK(alive == 0);
}

static void what_is_held_lives(void)
{
    static char code[4096];
    prepare();
    for (size_t i = 0; i < countof(kept); i++) {
        snprintf(code, sizeof code, "globalThis.kept = []; globalThis.make = %s; for (let n = 1; n < 60; n++) kept.push(make(n)); undefined", kept[i].make);
        js(code);
        JS_RunGC(rt);
        snprintf(code, sizeof code, "alive() >= 59 && kept.every((f, i) => { const n = i + 1; return %s && %s; })", kept[i].later, strstr(kept[i].later, "next()") ? "true" : kept[i].later);
        bool is_right = holds(code);
        CHECK(is_right);
        if (!is_right)
            printf("     %s\n", kept[i].name);
        js("delete globalThis.kept; delete globalThis.make; undefined");
        JS_RunGC(rt);
        CHECK(alive == 0);
    }
}

/// A dead ring beside a function that lives waits for a collection, as before. The answer is one for the whole call.
static void a_ring_beside_one_that_lives_waits(void)
{
    prepare();
    js("globalThis.kept = []; for (let n = 0; n < 60; n++) kept.push((() => { const m = mark(), k = mark(); function a() { return b && k; } function b() { return a; } function c() { return m && n; } a(); return c; })()); undefined");
    CHECK(holds("kept.every((f, n) => f() === n)"));
#ifndef FORCE_GC_AT_MALLOC
    CHECK(alive == 120);
#endif
    JS_RunGC(rt);
    CHECK(alive == 60 && holds("kept.every((f, n) => f() === n)"));
    js("delete globalThis.kept; undefined");
    JS_RunGC(rt);
    CHECK(alive == 0);
}

/// Memory runs out at each place of a call that leaves functions behind. It is refused or right. What was kept works, or says that its neighbour was
/// never made: those who still wait are made at the return, and there the call ended with the error.
static void no_memory_in_the_middle(void)
{
    prepare();
    js("globalThis.kept = []; globalThis.work = n => { const m = mark(); function a(d) { return d ? b(d - 1) : n; } function b(d) { return d ? c(d - 1) : m && n; } const c = d => d ? a(d - 1) : n; if (n % 2) kept.push(c); return a(7); }; work(1); work(2); undefined");
    int refused = 0;
    for (int bytes = 0; bytes < 3000; bytes += 16) {
        for (int n = 1; n < 3; n++) {
            char code[64];
            snprintf(code, sizeof code, "work(%d)", n);
            JS_SetMemoryLimit(rt, rt->malloc_state.malloc_size + bytes);
            JSValue ret = JS_Eval(ctx, code, strlen(code), "<work>", JS_EVAL_TYPE_GLOBAL);
            JS_SetMemoryLimit(rt, 0);
            if (JS_IsException(ret)) {
                refused++;
                JS_FreeValue(ctx, JS_GetException(ctx));
            } else {
                CHECK(JS_VALUE_GET_INT(ret) == n);
            }
        }
        CHECK(holds("kept.every(f => { try { return f(3) === 1; } catch (error) { return error instanceof ReferenceError; } })"));
    }
    CHECK(refused > 0);
    js("delete globalThis.kept; delete globalThis.work; undefined");
    JS_RunGC(rt);
    CHECK(alive == 0);
}

RUN_TESTS(
    { "what nobody holds dies at the return", what_nobody_holds_dies_at_the_return },
    { "what is held lives", what_is_held_lives },
    { "too many wait", too_many_wait },
    { "a ring beside one that lives waits", a_ring_beside_one_that_lives_waits },
    { "no memory in the middle", no_memory_in_the_middle }
)
