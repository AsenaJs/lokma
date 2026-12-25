#include "harness.h"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

/// `blocks()`: how many blocks of memory the engine has in use.
static JSValue say_blocks(JSContext *of, JSValueConst self, int argc, JSValueConst *argv)
{
    return JS_NewInt64(of, (int64_t)JS_GetRuntime(of)->malloc_state.malloc_count);
}

static void prepare(void)
{
    JSValue global = JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx, global, "blocks", JS_NewCFunction(ctx, say_blocks, "blocks", 0));
    JS_FreeValue(ctx, global);
    JS_RunGC(rt);
    JS_SetGCThreshold(rt, SIZE_MAX);
}

/// A function that is declared and never asked for costs no memory, neither while the call runs nor afterwards.
static void what_nobody_asks_for_is_not_made(void)
{
    prepare();
    js("globalThis.few = n => { let k = n; function a() { return k; } return blocks() - (k = 0); };"
       "globalThis.many = n => { let k = n; function a() { return b() + k; } function b() { return c() + k; } function c() { return d() + k; } function d() { return a() + k; } function e() { return f; } function f() { return e; } return blocks() - (k = 0); };"
       "for (let i = 0; i < 60; i++) { few(i); many(i); } undefined");
    CHECK(holds("(() => { let a = few(1), b = many(1); return a === b; })()"));
    CHECK(holds("(() => { const before = blocks(); for (let i = 0; i < 50; i++) many(i); return blocks() === before; })()"));
}

/// Many functions that lead to each other, and one that is let out, so all of them are made when the call returns. Whether each refers to the one above
/// it, to the one below, to one anywhere, or one in the middle to hundreds that nobody else refers to: every one is there and works.
static void one_that_is_let_out_takes_all_along(void)
{
    static const char *const kinds[] = { "(i, n) => i ? [i - 1] : []", "(i, n) => i < n - 1 ? [i + 1] : [0]", "(i, n) => i === n - 1 ? Array.from({ length: n - 1 }, (_, k) => k) : [(i + 1) % n]",
        "(i, n) => i === n - 1 ? [n - 2] : i === n - 2 ? Array.from({ length: n - 2 }, (_, k) => k) : []", "(i, n) => [(i * 7919 + 13) % n]", "(i, n) => [i * 2 + 1, i * 2 + 2, i >> 1].filter(k => k < n && k !== i)", "(i, n) => i % 300 ? [i - 1] : Array.from({ length: 300 }, (_, k) => i - 1 - k * 2).filter(k => k >= 0)" };
    js("globalThis.family = (n, to) => new Function('v', Array.from({ length: n }, (_, i) => `function f${i}(w) { return w ? [${to(i, n).map(k => 'f' + k).join()}] : v + ${i}; }`).join(' ') + ` return f${n - 1};`);"
       "globalThis.reached = (f, n) => { const seen = new Set([f]), left = [f]; while (left.length) for (const g of left.pop()(1)) if (!seen.has(g)) { seen.add(g); left.push(g); } return seen; }; undefined");
    for (size_t i = 0; i < countof(kinds); i++)
        for (int n = 2; n <= 700; n = n * 3 + 1) {
            char code[700];
            snprintf(code, sizeof code, "(() => { const to = %s, make = family(%d, to), one = make(1000), two = make(2000), all = [...reached(one, %d)], others = [...reached(two, %d)];"
                     "const want = new Set([%d]); for (const k of want) for (const m of to(k, %d)) want.add(m);"
                     "return all.length === want.size && others.length === want.size && all.every((f, k) => f !== others[k] && f(0) + 1000 === others[k](0) && f.name === 'f' + (f(0) - 1000) && want.has(f(0) - 1000)); })()", kinds[i], n, n, n, n - 1, n);
            CHECK(holds(code));
        }
    js("delete globalThis.family; delete globalThis.reached; undefined");
}

#ifndef FORCE_GC_AT_MALLOC
/// The seconds of the processor for a call that lets out the last of 8,000 functions, the least of five.
static double call_of(const char *to)
{
    char code[500];
    double least = 1e9;
    snprintf(code, sizeof code, "globalThis.make = new Function('v', Array.from({ length: 8000 }, (_, i) => { const k = (%s); return `function f${i}(w) { return ${k >= 0 && k < 8000 ? `w ? f${k}(w - 1) : v` : 'v'}; }`; }).join(' ') + ' return f%d;'); make(1); undefined", to, to[2] == '-' ? 7999 : 0);
    js(code);
    for (int i = 0; i < 5; i++) {
        clock_t from = clock();
        js("make(1); undefined");
        least = fmin(least, (double)(clock() - from) / CLOCKS_PER_SEC);
    }
    js("delete globalThis.make; undefined");
    return least;
}
#endif

/// Helpers first and the one that is let out last: each function refers to the one above it. That costs as much for each as the other way round. A second
/// way through all variables for each function would take seventy times as long with so many, so the bound is far from both.
static void a_chain_upwards_costs_one_way(void)
{
#ifndef FORCE_GC_AT_MALLOC
    double upwards = call_of("i - 1"), downwards = call_of("i + 1");
    CHECK(upwards < 12 * downwards);
    if (upwards >= 12 * downwards)
        printf("     8,000 functions: %.1f ms upwards, %.1f downwards\n", upwards * 1000, downwards * 1000);
#endif
}

/// What a script sees of functions that are made when they are asked for. Each is asked many times, so that it is translated.
static const char *const programs[] = {
    "n => { function f() { return n; } return f() === n && f === f && typeof f === 'function' && f.name === 'f' && f.length === 0; }",
    "n => { function f() { return g; } function g() { return f; } return f()()() === g && f !== g && g()().name === 'g'; }",
    "n => { const kept = []; function f() { return kept.length; } kept.push(f); kept.push(f); return kept[0] === kept[1] && kept[1]() === 2; }",
    "n => { const out = () => f; function f() { return n; } return out() === f && out()() === n; }",
    "n => { const later = (() => { function f() { return g() + 1; } function g() { return n; } return { f: () => f, g: () => g }; })(); return later.f()() === n + 1 && later.g() === later.g() && later.f() === later.f(); }",
    "n => { const read = (() => { function f() { return h() + 1; } function g() { return n; } function h() { return g(); } return f; })(); return read() === n + 1; }",
    "n => { function f() { return 1; } f = 5; return f === 5; }",
    "n => { const write = v => { f = v; }; function f() { return 1; } write(7); return f === 7; }",
    "n => { const write = v => { f = v; }; function f() { return 1; } const first = f; write(7); return f === 7 && first() === 1; }",
    "n => { const add = () => f += ''; function f() { return 1; } return add().startsWith('function f()') && typeof f === 'string'; }",
    "n => { function f() { return 1; } var f; return f() === 1; }",
    "n => { function f() { return 1; } var f = 2; return f === 2; }",
    "n => { function f() { return 1; } function f() { return 2; } return f() === 2; }",
    "n => (function (f) { function f() { return 2; } return f() === 2; })(1)",
    "n => (function (f, g = () => f) { function f() { return 2; } return f() === 2 && g() === 1; })(1)",
    "n => (function () { function arguments() { return 3; } return typeof arguments === 'function' && arguments() === 3; })(1)",
    "n => { function f() { return new.target === f; } return new f() instanceof f && f() === false; }",
    "n => { function F() { this.v = n; } F.prototype.w = function () { return this.v; }; return new F().w() === n && F.prototype.constructor === F; }",
    "n => { let s = 0; for (let i = 0; i < 5; i++) { function f() { return i; } s += f(); } return s === 10; }",
    "n => { function f(d) { return d ? g(d - 1) : n; } function g(d) { return d ? f(d - 1) : n; } return f(9) === n; }",
    "n => { function f() { throw new Error(g.name); } function g() {} try { f(); } catch (error) { return error.message === 'g' && error.stack.includes('f'); } }",
    "n => { function f(a, b) { return a + b; } return f(n, g()) === n + 1 && f.length === 2; function g() { return 1; } }",
    "n => { function f(v) { return v; } return f(f(f(n))) === n && f(n, f = 4) === n && f === 4; }",
    "n => { const o = { f }; function f() { return this === o; } return o.f() && Object.keys(o)[0] === 'f'; }",
    "n => { function *f() { yield g(); } async function a() { return n; } function g() { return n; } return [...f()][0] === n && a() instanceof Promise; }",
    "n => (function *() { function f() { return g(); } function g() { return n; } yield f; })().next().value() === n",
    "n => { class A { m() { return f(); } } function f() { return n; } return new A().m() === n; }",
    "n => { function f() { return eval('n'); } return f() === n; }",
    "(() => { let saved; return n => { function outer(n, saved) { function g() { return -1; } function f() { return n; } if (saved) g = saved; function h() { return typeof g === 'function' ? f() : 0; } return [h(), f]; } const [answer, f] = outer(n, saved); saved = f; return answer === n; }; })()",
    "(() => { let saved; return n => { function outer(n, saved) { function g() { return -1; } function f(d) { return d ? f(d - 1) : n; } g = saved ?? g; const h = d => (g, f(d)); return [h(2), f, g(0)]; } const [answer, f, old] = outer(n, saved); saved = f; return answer === n && old === (n - 1 || -1); }; })()",
    "n => { const w = new WeakRef(f); function f() { return n; } return w.deref() === f && w.deref()() === n; }",
    "n => { function f() { return n; } const { name, length } = f; return name === 'f' && length === 0 && `${f}` === 'function f() { return n; }'; }",
};

/// One function of a call is made and refers to others that still wait. If nobody holds it when the call returns, the others are not made for it, and
/// all of it is gone at once and not when the collector comes. If somebody holds it they are made, and work.
static void what_waits_when_nobody_is_left_is_not_made(void)
{
    prepare();
    js("globalThis.asked = n => { let k = n; function a(deep) { return deep ? b() + c() : k; } function b() { return a(0) + c(); } function c() { return a(0) + 1; } return a(0); };"
       "globalThis.held = n => { let k = n; function a(deep) { return deep ? b() + c() : k; } function b() { return a(0) + c(); } function c() { return a(0) + 1; } return a; };"
       "globalThis.rounds = n => { let sum = 0; for (let i = 0; i < n; i++) sum += asked(i); return sum; }; for (let i = 0; i < 60; i++) asked(i); rounds(60); undefined");
    CHECK(holds("(() => { rounds(10); const before = blocks(); const sum = rounds(1000); return sum === 499500 && blocks() - before < 10; })()"));
    CHECK(holds("(() => { const all = []; for (let i = 0; i < 60; i++) all.push(held(i)); return all.every((f, i) => f(0) === i && f(1) === 3 * i + 2); })()"));
    js("for (const k of ['asked', 'held', 'rounds']) delete globalThis[k]; undefined");
}

static void a_script_sees_no_difference(void)
{
    static char code[4096];
    prepare();
    for (size_t i = 0; i < countof(programs); i++) {
        snprintf(code, sizeof code, "(() => { const program = %s; let right = true; for (let n = 1; n < 60; n++) right &&= program(n) === true; return right; })()", programs[i]);
        bool is_right = holds(code);
        CHECK(is_right);
        if (!is_right)
            printf("     %s\n", programs[i]);
    }
}

/// Memory runs out where a function is made: at a read, or at the return for one that is kept. The call ends with the error or is right, and nothing that is kept finds a neighbour that is missing without an error.
static void no_memory_for_a_function(void)
{
    prepare();
    js("globalThis.kept = []; globalThis.work = n => { let k = n; function a() { return b() + k; } function b() { return c() + k; } function c() { return k; } function d() { return a() + b() + c(); } if (n % 2) kept.push(d); return c(); }; work(1); work(2); kept.length = 0; undefined");
    JSValue global = JS_GetGlobalObject(ctx), work = JS_GetPropertyStr(ctx, global, "work");
    int refused = 0;
    for (int bytes = 0; bytes < 4000; bytes += 8) {
        for (int n = 1; n < 3; n++) {
            JSValue argument = JS_NewInt32(ctx, n);
            JS_SetMemoryLimit(rt, rt->malloc_state.malloc_size + bytes);
            JSValue ret = JS_Call(ctx, work, JS_UNDEFINED, 1, vc(&argument));
            JS_SetMemoryLimit(rt, 0);
            if (JS_IsException(ret)) {
                refused++;
                JS_FreeValue(ctx, JS_GetException(ctx));
            } else {
                CHECK(JS_VALUE_GET_INT(ret) == n && !JS_HasException(ctx));
            }
        }
        CHECK(holds("kept.every(f => { try { return f() === 6; } catch (error) { return error instanceof ReferenceError; } })"));
        js("kept.length = 0; undefined");
    }
    CHECK(refused > 0);
    JS_FreeValue(ctx, work);
    JS_FreeValue(ctx, global);
}

/// How many functions stand among the constants of `value`, at any depth, or -1 if one of them does not know the function around it.
static int functions_inside(JSValueConst value)
{
    if (JS_VALUE_GET_TAG(value) != JS_TAG_FUNCTION_BYTECODE)
        return 0;
    JSFunctionBytecode *b = JS_VALUE_GET_PTR(value);
    int count = 0;
    for (int i = 0; i < b->cpool_count; i++) {
        int inside = functions_inside(b->cpool[i]);
        if (inside < 0 || (JS_VALUE_GET_TAG(b->cpool[i]) == JS_TAG_FUNCTION_BYTECODE && ((JSFunctionBytecode *)JS_VALUE_GET_PTR(b->cpool[i]))->maker != b))
            return -1;
        count += inside + (JS_VALUE_GET_TAG(b->cpool[i]) == JS_TAG_FUNCTION_BYTECODE);
    }
    return count;
}

/// The bytecode is written and read again, and still knows which functions wait, that their variables may be written to, and which function is around
/// which.
static void after_writing_and_reading(void)
{
    static char code[4096];
    prepare();
    for (size_t i = 0; i < countof(programs); i++) {
        if (strstr(programs[i], "eval") || strstr(programs[i], "${f}") || strstr(programs[i], "f += ''"))
            continue;
        snprintf(code, sizeof code, "globalThis.right = true; { const program = %s; for (let n = 1; n < 60; n++) right &&= program(n) === true; }", programs[i]);
        JSValue compiled = JS_Eval(ctx, code, strlen(code), "written.js", JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY);
        size_t size;
        uint8_t *bytes = JS_WriteObject(ctx, &size, compiled, JS_WRITE_OBJ_BYTECODE);
        int count = functions_inside(compiled);
        CHECK(count > 0);
        JS_FreeValue(ctx, compiled);
        CHECK(bytes != NULL);
        JSValue read = JS_ReadObject(ctx, bytes, size, JS_READ_OBJ_BYTECODE);
        js_free(ctx, bytes);
        CHECK(!JS_IsException(read));
        CHECK(functions_inside(read) == count);
        JS_FreeValue(ctx, JS_EvalFunction(ctx, read));
        bool is_right = holds("right");
        CHECK(is_right);
        if (!is_right)
            printf("     %s\n", programs[i]);
    }
}

RUN_TESTS(
    { "what nobody asks for is not made", what_nobody_asks_for_is_not_made },
    { "what waits when nobody is left is not made", what_waits_when_nobody_is_left_is_not_made },
    { "one that is let out takes all along", one_that_is_let_out_takes_all_along },
    { "a chain upwards costs one way", a_chain_upwards_costs_one_way },
    { "a script sees no difference", a_script_sees_no_difference },
    { "no memory for a function", no_memory_for_a_function },
    { "after writing and reading", after_writing_and_reading }
)
