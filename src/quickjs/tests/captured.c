#include "harness.h"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static JSVarRef **var_refs_of(JSValueConst function)
{
    return JS_VALUE_GET_OBJ(function)->u.func.var_refs;
}

/// `sameVariable(f, g)`: whether the first captured variable of both functions is the same one.
static JSValue same_variable(JSContext *of, JSValueConst self, int argc, JSValueConst *argv)
{
    return js_bool(var_refs_of(argv[0])[0] == var_refs_of(argv[1])[0]);
}

/// `addressOf(f)`: where the first captured variable of the function is.
static JSValue address_of(JSContext *of, JSValueConst self, int argc, JSValueConst *argv)
{
    return JS_NewFloat64(of, (double)(uintptr_t)var_refs_of(argv[0])[0]);
}

/// `held()`: how many captured variables the frames of the engine hold at the moment.
static JSValue held(JSContext *of, JSValueConst self, int argc, JSValueConst *argv)
{
    return JS_NewInt64(of, rt->var_refs_held);
}

static JSValue is_inside(JSContext *of, JSValueConst self, int argc, JSValueConst *argv)
{
    return js_bool(JS_VALUE_GET_OBJ(argv[0])->var_refs_inside);
}

static void prepare(void)
{
    JSValue global = JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx, global, "sameVariable", JS_NewCFunction(ctx, same_variable, "sameVariable", 2));
    JS_SetPropertyStr(ctx, global, "addressOf", JS_NewCFunction(ctx, address_of, "addressOf", 1));
    JS_SetPropertyStr(ctx, global, "held", JS_NewCFunction(ctx, held, "held", 0));
    JS_SetPropertyStr(ctx, global, "isInside", JS_NewCFunction(ctx, is_inside, "isInside", 1));
    JS_FreeValue(ctx, global);
    js("globalThis.call = f => f()");
}

/// `holds`, many times so that the function is translated, and nothing may be held afterwards.
static bool right_each_time(const char *body)
{
    static char code[16384];
    snprintf(code, sizeof(code), "globalThis.once = %s; var right = true; for (let i = 0; i < 60; i++) right &&= once(i) === true; right", body);
    bool right = holds(code);
    if (rt->var_refs_held != 0)
        printf("     %lld captured variables are held for ever\n", (long long)rt->var_refs_held);
    return right && rt->var_refs_held == 0;
}

static void the_next_closure_finds_the_variable(void)
{
    prepare();
    CHECK(right_each_time("function (i) { let a = i, f = () => a; const at = addressOf(f); f = null; f = () => a; return addressOf(f) === at && f() === i && held() === 1 }"));
    CHECK(right_each_time("function (i) { let sum = 0; const a = 1, b = 2; for (let k = 0; k < 20; k++) sum += call(() => a + b); return sum === 60 && held() === 2 }"));
    CHECK(right_each_time("function (i) { let a = i; const f = () => a, g = v => { a = v }; g(7); return sameVariable(f, g) && f() === 7 && a === 7 }"));
    CHECK(right_each_time("function (i) { const f = (() => i); return isInside(f) && f() === i }"));
}

static void frames_that_return(void)
{
    CHECK(right_each_time("function (i) { const a = { i }; call(() => a); return true }"));
    CHECK(right_each_time("function (i) { const make = () => { let n = i; return [() => n, () => ++n] }; const [read, add] = make(); add(); add(); return read() === i + 2 }"));
    CHECK(right_each_time("function (i) { const make = v => () => () => v; return make({ i })()().i === i }"));
    CHECK(right_each_time("function (i) { const f = n => n === 0 ? [] : [() => n, ...f(n - 1)]; return f(20).every((g, k) => g() === 20 - k) }"));
}

static void frames_that_throw(void)
{
    CHECK(right_each_time("function (i) { const f = () => { const a = i; call(() => { if (a === i) throw a }) }; try { f() } catch (e) { return e === i } }"));
    CHECK(right_each_time("function (i) { let kept; const f = () => { const a = { i }; kept = () => a; null.x }; try { f() } catch {} return kept().i === i }"));
    CHECK(right_each_time("function (i) { const f = () => { let a = i; try { call(() => { a++; throw 1 }) } catch { a++ } finally { call(() => a++) } return a }; return f() === i + 3 }"));
    CHECK(right_each_time("function (i) { const f = n => { const a = n; return call(() => f(a + 1)) }; try { f(0) } catch (e) { return e instanceof RangeError } }"));
}

/// Machine code gives a frame to the interpreter at an instruction it does not know, here `with` and `eval`, and when something was thrown. What the frame holds goes with it.
static void frames_that_the_interpreter_goes_on_with(void)
{
    CHECK(right_each_time("function (i) { var a = i; const at = addressOf(() => a); with ({ b: 1 }) var c = b; return addressOf(() => a) === at && held() === 2 && c === 1 }"));
    CHECK(right_each_time("function (i) { var a = i; const at = addressOf(() => a); with ({ b: 1 }) { call(() => a + b); a += b } const f = () => a; return addressOf(f) === at && f() === i + 1 }"));
    CHECK(right_each_time("function (i) { const f = () => { var a = i; call(() => a); with ({ b: a }) { call(() => a); throw b } }; try { f() } catch (e) { return e === i } }"));
    CHECK(right_each_time("function (i) { let a = i; const at = addressOf(() => a); try { null.x } catch { call(() => a++) } return addressOf(() => a) === at && a === i + 1 }"));
    CHECK(right_each_time("function (i) { const all = []; for (let k = 0; k < 4; k++) { all.push(() => k); with ({ b: k }) call(() => k + b) } return all.map(f => f()).join() === '0,1,2,3' }"));
}

static int asked;

static int stop_after(JSContext *of, void *opaque)
{
    return ++asked >= *(int *)opaque;
}

/// An interrupt ends a frame at a loop or a call, wherever the program is just then.
static void frames_that_are_stopped(void)
{
    for (int after = 1; after < 12; after++) {
        asked = 0;
        JS_SetInterruptHandler(rt, stop_after, &after);
        static const char code[] = "(() => { const run = () => { let a = 1; const deeper = () => { let b = a; for (;;) call(() => { a += b }) }; call(() => deeper()) }; run() })()";
        JSValue value = JS_Eval(ctx, code, strlen(code), "stopped.js", JS_EVAL_TYPE_GLOBAL);
        CHECK(JS_IsException(value));
        JS_SetInterruptHandler(rt, NULL, NULL);
        JS_FreeValue(ctx, JS_GetException(ctx));
        CHECK(rt->var_refs_held == 0);
    }
}

static void each_turn_has_its_own_variable(void)
{
    CHECK(right_each_time("function (i) { const all = []; for (let k = 0; k < 5; k++) all.push(() => k, () => k++); all[1](); return all.filter((f, n) => n % 2 === 0).map(f => f()).join() === '1,1,2,3,4' }"));
    CHECK(right_each_time("function (i) { const all = []; for (const v of [1, 2, 3]) { const w = v * 2; all.push(() => v + w); call(() => w) } return all.map(f => f()).join() === '3,6,9' }"));
    CHECK(right_each_time("function (i) { let out = []; for (let k = 0; k < 9; k++) { if (k === 2) continue; if (k === 5) break; const f = () => k; out.push(f) } return out.map(f => f()).join() === '0,1,3,4' }"));
}

/// The `arguments` of a generator capture its parameters before it becomes a coroutine, which then keeps its variables itself. The closures of default parameters are made before that too, but the frame has left the scope of the parameters by then.
static void coroutines(void)
{
    CHECK(right_each_time("function (i) { function* g(a, b) { arguments[0] = i; yield a; const f = () => a + b; a++; b++; yield arguments[0] + arguments[1]; yield f } const it = g(1, 2); return it.next().value === i && it.next().value === i + 4 && it.next().value() === i + 4 }"));
    CHECK(right_each_time("function (i) { function* g(a) { arguments[0] = i; yield () => a } g(1); const it = g(1), f = it.next().value; g({ it }).next(); return f() === i }"));
    CHECK(right_each_time("function (i) { let kept; function* g(a) { kept = arguments; yield a; a = 7; yield a } const it = g(i); it.next(); kept[0]++; return it.next().value === 7 && kept[0] === 7 }"));
    CHECK(right_each_time("function (i) { const made = []; async function* g(a) { made.push(arguments); yield a } g(i); g(i).next(); return made.length === 1 && made[0][0] === i }"));
    CHECK(right_each_time("function (i) { function* g(a = i, f = () => a, add = () => ++a, h = call(() => a)) { yield f(); add(); yield f(); return h } const it = g(); return it.next().value === i && it.next().value === i + 1 && it.next().value === i }"));
    CHECK(right_each_time("function (i) { function* g(a = i, f = () => a) { yield f } const f = g().next().value; return f() === i }"));
    CHECK(right_each_time("function (i) { function* g(a = i, f = () => a) { yield f(); yield 2 } g(); const it = g(); it.next(); return true }"));
    CHECK(right_each_time("function (i) { function* g(a = i, f = () => a) { try { yield () => a } finally { call(() => a++) } } const it = g(), f = it.next().value; it.return(); return f() === i + 1 }"));
    CHECK(right_each_time("function (i) { function* g(a = i, f = (() => { throw a })()) {} try { g() } catch (e) { return e === i } }"));
    js("globalThis.results = []; globalThis.wait = async v => { await null; return v };"
       "globalThis.start = async (a, f = () => a) => { let b = a; call(() => b); await null; b++; const g = () => b + f(); results.push(await wait(g()), call(g)); return g };"
       "globalThis.steps = async function* (a, f = () => a) { for (let k = 0; k < 3; k++) { yield () => k + f(); call(() => k) } };"
       "for (let i = 0; i < 60; i++) { start(i).then(g => results.push(g())); steps(i).next(); (async () => { for await (const f of steps(i)) results.push(f()) })() }");
    jobs();
    CHECK(holds("results.length === 60 * 6 && results.reduce((a, b) => a + b, 0) === (() => { let s = 0; for (let i = 0; i < 60; i++) s += 3 * (2 * i + 1) + 3 * i + 3; return s })()"));
    js("delete globalThis.results; delete globalThis.start; delete globalThis.steps");
    collect();
    CHECK(rt->var_refs_held == 0);
}

static void other_ways_to_capture(void)
{
    CHECK(right_each_time("function (i, x) { const f = () => arguments.length + i; arguments[0] = 5; return f() === 6 && i === 5 }"));
    CHECK(right_each_time("function (i) { var a = i; const f = eval('() => a'); a++; return f() === i + 1 && eval('call(() => a)') === i + 1 }"));
    CHECK(right_each_time("function (i) { var a = i; with ({ b: 1 }) { var f = () => a + b } return f() === i + 1 }"));
    CHECK(right_each_time("function (i) { class C { #p = i; read = () => this.#p; static make = () => new C } return C.make().read() === i }"));
    char code[8192] = "function (i) { const ", *at = code + strlen(code);
    for (int k = 0; k < 60; k++)
        at += sprintf(at, "%sv%d = i + %d", k ? ", " : "", k, k);
    at += sprintf(at, "; const small = () => v1, large = () => ");
    for (int k = 0; k < 60; k++)
        at += sprintf(at, "%sv%d", k ? " + " : "", k);
    sprintf(at, "; return isInside(small) && !isInside(large) && large() === 60 * i + 1770 && call(large) === large() }");
    CHECK(right_each_time(code));
}

RUN_TESTS(
    { "the next closure finds the variable", the_next_closure_finds_the_variable },
    { "frames that return", frames_that_return },
    { "frames that throw", frames_that_throw },
    { "frames that the interpreter goes on with", frames_that_the_interpreter_goes_on_with },
    { "frames that are stopped", frames_that_are_stopped },
    { "each turn has its own variable", each_turn_has_its_own_variable },
    { "coroutines", coroutines },
    { "other ways to capture", other_ways_to_capture })
