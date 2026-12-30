#include "harness.h"
#include "../glue/error.c"

size_t Bun__stringSyntheticAllocationLimit = UINT32_MAX;
#include "../glue/node_vm.c"
#include "../glue/language.c"

static bool is_forbidden;
static uint8_t strings_mode;
static LkValue private_symbols[LK_PRIVATE_COUNT];
static JSValue buffer_prototype;

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

void Bun__remapStackFramePositions(void *bun_vm, ErrorZigFrame *frames, size_t count)
{
}

void Bun__reportUnhandledError(JSContext *context, LkValue error)
{
    give("reported", lk_exception_value(error));
}

void Bun__reportError(JSContext *context, LkValue error)
{
    Bun__reportUnhandledError(context, error);
}

uintptr_t lk_lend_stack_to_report(JSRuntime *engine)
{
    return 0;
}

void lk_take_back_stack(JSRuntime *engine, uintptr_t limit)
{
}

BunString Bun__inspect_singleline(JSContext *context, LkValue value)
{
    JSValue text = JS_JSONStringify(context, lk_decode(value), JS_UNDEFINED, JS_UNDEFINED);
    BunString result = lk_to_bun(context, text);
    JS_FreeValue(context, text);
    return result;
}

LkValue Bun__Process__getExecArgv(JSContext *context)
{
    return LK_UNDEFINED;
}

void lk_forbid_execution(JSRuntime *runtime)
{
    is_forbidden = true;
}

bool JSC__VM__executionForbidden(JSRuntime *runtime)
{
    return is_forbidden;
}

bool Bun__isCodeGenerationDisallowedByTrimming(void)
{
    return false;
}

uint8_t Bun__codeGenerationFromStrings(void)
{
    return strings_mode;
}

static bool is_strict_by_flags;

bool Bun__isCodeGenerationFromStringsStrictByFlags(void)
{
    return is_strict_by_flags;
}

bool collation_install(JSContext *ctx)
{
    return true;
}

bool intl_format_install(JSContext *ctx)
{
    return true;
}

bool json_install(JSContext *context)
{
    return true;
}

void lk_realm_derive(JSContext *derived, JSContext *from)
{
}

bool lk_coverage_define_counters(JSContext *context)
{
    return true;
}

bool lk_vm_define_temporal(JSContext *context)
{
    return true;
}

bool lk_intl_define(JSContext *context)
{
    return true;
}

bool lk_wasm_define(JSContext *context)
{
    return true;
}

JSContext *lk_realm_default(JSContext *context)
{
    return ctx;
}

JSContext *lk_realm_create_shadow(JSContext *from)
{
    return lk_node_vm_create_shadow(from);
}

LkValue LK_JS_CALL BunObject_getter_main(JSContext *context)
{
    return lk_own(context, JS_NewString(context, "/project/main.js"));
}

LkValue lk_private_symbol(JSRuntime *runtime, LkPrivateName name)
{
    if (private_symbols[name] == LK_EMPTY)
        private_symbols[name] = lk_peek(JS_NewPrivateSymbol(ctx, "private"));
    return private_symbols[name];
}

static LkValue collect_garbage(JSContext *context, LkCallFrame *frame)
{
    collect();
    return LK_UNDEFINED;
}

void JSC__JSGlobalObject__addGc(JSContext *context)
{
    JS_DefinePropertyValueStr(context, context->global_obj, "gc", lk_new_host_function(context, "gc", 0, collect_garbage, false), JS_PROP_C_W_E);
}

LkValue JSBuffer__prototype(JSContext *context)
{
    return lk_peek(buffer_prototype);
}

uint64_t highway_xxhash3_64(const uint8_t *input, size_t length, uint64_t seed)
{
    uint64_t hash = 14695981039346656037ull ^ seed;
    for (size_t i = 0; i < length; i++)
        hash = (hash ^ input[i]) * 1099511628211ull;
    return hash;
}

static int signals;

void Bun__onPosixSignal(int number)
{
    signals++;
}

void Bun__ensureSignalHandler(void)
{
}

/// The file that the last `import()` came from.
static char imported_from[64];

static int test_import(JSContext *context, JSValueConst function, JSValueConst referrer, JSValueConst specifier, JSValueConst attributes, JSImportPhase phase, JSValueConst *resolving_functions, void *opaque)
{
    JSValue text = JS_NewString(context, "default loader");
    const char *from = JS_ToCString(context, referrer);
    snprintf(imported_from, sizeof(imported_from), "%s", from ? from : "?");
    JS_FreeCString(context, from);
    CHECK(context == ctx);
    JS_FreeValue(context, JS_Call(context, resolving_functions[0], JS_UNDEFINED, 1, vc(&text)));
    JS_FreeValue(context, text);
    return 0;
}

static LkValue interrupt(JSContext *context, LkCallFrame *frame)
{
    raise(SIGINT);
    return LK_UNDEFINED;
}

static LkValue sleep_for(JSContext *context, LkCallFrame *frame)
{
    struct timespec time = { .tv_nsec = JS_VALUE_GET_INT(lk_decode(frame->argv[0])) * 1000000l };
    nanosleep(&time, NULL);
    return LK_UNDEFINED;
}

static const char prelude[] =
    "var { Script, createContext, isContext, compileFunction, DONT_CONTEXTIFY, USE_MAIN_CONTEXT_DEFAULT_LOADER } = vm;\n"
    "var runInContext = (code, context, options) => new Script(code, options).runInContext(context, typeof options === 'string' ? undefined : options);\n"
    "var runInThisContext = (code, options) => new Script(code, options).runInThisContext(options);\n"
    "var runInNewContext = (code, object, options) => new Script(code, options).runInNewContext(object, options);\n"
    "var text = value => JSON.stringify(value);\n"
    "var failure = body => { try { return ['returned', body()] } catch (error) { return error } };\n"
    "var top = (error, lines) => error.stack.split('\\n').slice(0, lines).join('|');\n";

static void setup(void)
{
    lk_error_install(ctx);
    JS_SetImportCallFunc(rt, test_import, NULL);
    buffer_prototype = lk_dup(js("Object.create(Uint8Array.prototype)"));
    LkValue binding = createNodeVMBinding(ctx);
    CHECK(binding != LK_EMPTY);
    give("vm", binding);
    give("interrupt", lk_own(ctx, lk_new_host_function(ctx, "interrupt", 0, interrupt, false)));
    give("sleep", lk_own(ctx, lk_new_host_function(ctx, "sleep", 1, sleep_for, false)));
    give("collect", lk_own(ctx, lk_new_host_function(ctx, "collect", 0, collect_garbage, false)));
    CHECK(js(prelude) != LK_EMPTY);
}

static bool js_is(const char *expression, const char *expected)
{
    LkValue result = js(expression);
    JSValue error = result == LK_EMPTY ? JS_GetException(ctx) : JS_UNDEFINED;
    const char *text = JS_ToCString(ctx, result == LK_EMPTY ? error : lk_decode(result));
    bool is_same = text && !strcmp(text, expected);
    if (!is_same)
        printf("     is: %s\n", text ? text : "?");
    JS_FreeCString(ctx, text);
    JS_FreeValue(ctx, error);
    return is_same;
}

#define IS(expression, expected) CHECK(js_is(expression, expected))

static void scripts_are_counted_while_blocks_are(void)
{
    js("globalThis.c = createContext({})");
    JS_SetBlockCounting(rt, true);
    IS("runInThisContext('function counted() { return 1 } counted(); counted()', { filename: 'file:///counted-script.js' })", "1");
    IS("runInContext('(() => 2)()', c, { filename: 'file:///counted-elsewhere.js' })", "2");
    JS_SetBlockCounting(rt, false);
    const JSCountedScript *script = NULL;
    for (int i = 0; JS_GetCountedScript(rt, i); i++)
        if (!strcmp(JS_GetCountedScript(rt, i)->filename, "file:///counted-script.js"))
            script = JS_GetCountedScript(rt, i);
    CHECK(script && script->range_count == 2);
    CHECK(script && script->range_count == 2 && script->ranges[1].kind == JS_COUNTED_FUNCTION && script->ranges[1].count == 2);
    for (int i = 0; JS_GetCountedScript(rt, i); i++)
        if (!strcmp(JS_GetCountedScript(rt, i)->filename, "file:///counted-elsewhere.js"))
            script = JS_GetCountedScript(rt, i);
    CHECK(script && script->range_count == 2 && script->ranges[1].count == 1);
}

static bool is_compiled(const char *source, bool without_state)
{
    JSValue function = JS_Eval(ctx, source, strlen(source), "file.js", JS_EVAL_TYPE_GLOBAL);
    LkStateSlot *slot = &lk_runtime_of(rt)->states[LK_UNIT_NODEVM];
    LkStateSlot kept = *slot;
    if (without_state)
        *slot = (LkStateSlot){ 0 };
    bool is = JS_IsFunction(ctx, function) && lk_is_compiled_text(ctx, JS_GetFunctionBytecode(function));
    CHECK(!without_state || !slot->state);
    *slot = kept;
    JS_FreeValue(ctx, function);
    return is;
}

static void compiled_text_is_told_from_files(void)
{
    CHECK(is_compiled("(0, eval)('(function () {})')", true));
    CHECK(is_compiled("new Function('return 1')", true));
    CHECK(!is_compiled("(function () {})", true));
    CHECK(is_compiled("(0, eval)('(function () {})')", false));
    CHECK(is_compiled("new Function('return 1')", false));
    CHECK(is_compiled("new Script('(function () {})').runInThisContext()", false));
    CHECK(!is_compiled("(function () {})", false));
}

static void names(void)
{
    js("var sandbox = { a: 1, Math: 'mine' }; sandbox.peek = name => sandbox[name]; var c = createContext(sandbox)");
    CHECK(holds("c === sandbox && isContext(c) && !isContext({}) && createContext(c) === c"));
    IS("text([runInContext('a = a + 1; a', c), c.a])", "[2,2]");
    IS("text([runInContext('b = 3; b', c), c.b])", "[3,3]");
    IS("text([runInContext('var y = 5; y = y + 1; peek(\"y\")', c), c.y])", "[6,6]");
    IS("text([runInContext('var y; y', c), c.y])", "[6,6]");
    IS("text([runInContext('function twice(v) { return v * 2 } twice(4)', c), c.twice(5)])", "[8,10]");
    IS("text([runInContext('let hidden = 1; const fixed = 2; hidden + fixed', c), 'hidden' in c, runInContext('hidden + 1', c)])", "[3,false,2]");
    IS("c.y = 100; runInContext('y', c)", "100");
    IS("text([runInContext('[] instanceof Array', c), runInContext('[]', c) instanceof Array, runInContext('Math', c)])", "[true,false,\"mine\"]");
    IS("text([runInContext('delete b', c), 'b' in c, runInContext('typeof b', c)])", "[true,false,\"undefined\"]");
    IS("text([runInContext('this === globalThis', c), runInContext('globalThis.q = 1; q', c), c.q])", "[true,1,1]");
    IS("failure(() => runInContext('nope', c)).name", "ReferenceError");
    IS("runInContext('typeof nope', c)", "undefined");
    IS("runInContext('globalThis.nope', c)", "undefined");
    IS("text(runInContext('[\"a\" in globalThis, \"nope\" in globalThis, \"Array\" in globalThis]', c))", "[true,false,true]");
    IS("failure(() => runInContext('\"use strict\"; undeclared = 1', c)).name", "ReferenceError");
    IS("failure(() => runInContext('let let', c)).name", "SyntaxError");
    IS("c.self = c; runInContext('self === globalThis', c)", "true");
    IS("text(runInContext('Object.keys(globalThis).sort()', c))", "[\"Math\",\"a\",\"peek\",\"q\",\"self\",\"twice\",\"y\"]");
    IS("runInContext('Object.getOwnPropertyNames(globalThis).includes(\"Array\")', c)", "true");
    IS("runInContext('Object.prototype.toString.call(globalThis) + typeof console.log(1) + typeof atob + typeof performance', c)", "[object Object]undefinedundefinedundefined");
    IS("runInContext('typeof unnamed; unnamed = Symbol(); typeof unnamed', c) + ('unnamed' in c)", "symbolfalse");
}

static void inherited(void)
{
    js("var parent = { inherited: 1, get computed() { return this === c } }; var c = createContext(Object.create(parent))");
    IS("text([runInContext('inherited', c), runInContext('computed', c)])", "[1,true]");
    IS("runInContext('inherited += 1; inherited', c) + text(Object.keys(c))", "2[\"inherited\"]");
    js("var d = createContext(Object.create({ late: 1 }))");
    IS("text([runInContext('Reflect.has(globalThis, \"late\")', d), runInContext('globalThis.hasOwnProperty(\"late\")', d)])", "[false,false]");
    IS("failure(() => runInContext('\"use strict\"; late = 2', d)).name", "ReferenceError");
    IS("runInContext('Object.setPrototypeOf(globalThis, { up: 5, get me() { return this === globalThis } }); text = up + String(me)', d)", "5true");
    IS("runInContext('toString.call(1)', createContext({}))", "[object Number]");
    IS("runInContext('Object.setPrototypeOf(globalThis, new Proxy({}, {})); typeof gone', d)", "undefined");
    IS("failure(() => runInContext('gone', d)).name", "ReferenceError");
}

static void proxies(void)
{
    js("var log = []; var target = { a: 1 };"
       "var c = createContext(new Proxy(target, { get(t, k, r) { log.push('get ' + String(k)); return Reflect.get(t, k, r) }, set(t, k, v) { log.push('set ' + k); t[k] = v; return true } }))");
    IS("runInContext('a', c) + log.join()", "1get a");
    IS("log.length = 0; runInContext('b = 2', c) + log.join() + target.b", "2set b2");
    IS("runInContext('typeof nope', c)", "undefined");
    js("var plain = createContext(new Proxy({ a: 7 }, {}))");
    IS("runInContext('a', plain)", "7");
    IS("failure(() => runInContext('nope', plain)).name", "ReferenceError");
    js("var refuses = createContext(new Proxy({}, { set() { return false } }))");
    IS("runInContext('me = 1; typeof me', refuses)", "undefined");
    js("var circle = createContext({}); Object.setPrototypeOf(circle, new Proxy(circle, {}))");
    IS("failure(() => runInContext('nope', circle)).name", "RangeError");
    js("var broken = {}; Object.defineProperty(broken, 'x', { value: 1 }); var lies = createContext(new Proxy(broken, { get() { return 2 } }))");
    IS("failure(() => runInContext('x', lies)).name", "TypeError");
}

static void descriptors(void)
{
    js("var c = createContext(Object.freeze({ a: 1 }))");
    IS("text([runInContext('a = 2; a', c), runInContext('b = 2; typeof b', c)])", "[1,\"undefined\"]");
    IS("failure(() => runInContext('\"use strict\"; a = 2', c)).name", "TypeError");
    IS("runInContext('var q = 2; typeof q', c)", "undefined");
    js("var asked = createContext(DONT_CONTEXTIFY); var seen = [];"
       "Object.setPrototypeOf(runInContext('this', asked), Object.create(new Proxy({}, { has(t, k) { seen.push('has ' + String(k)); return k in t }, get(t, k) { seen.push('get ' + String(k)); return t[k] } })));"
       "seen.length = 0");
    IS("failure(() => runInContext('missingName', asked)).name", "ReferenceError");
    IS("text([runInContext('typeof missingName', asked), seen.includes('has missingName'), seen.includes('get missingName')])", "[\"undefined\",true,false]");
    js("var refusing = createContext(new Proxy({}, { getOwnPropertyDescriptor(t, k) { if (k !== 'trapped') return Reflect.getOwnPropertyDescriptor(t, k); Object.setPrototypeOf(outside, null); throw new Error('trap') } }));"
       "var outside = runInContext('this', refusing); Object.setPrototypeOf(outside, new Proxy({}, { has: () => false, get: () => 5 }))");
    IS("failure(() => runInContext('trapped', refusing)).message", "trap");
    IS("text(runInContext('var gone = 1; function f() {} [delete gone, delete f, typeof gone, typeof f]', createContext({})))", "[false,false,\"number\",\"function\"]");
    IS("var k = createContext({}); runInContext('var gone = 1', k); text(Object.getOwnPropertyDescriptor(k, 'gone'))", "{\"value\":1,\"writable\":true,\"enumerable\":true,\"configurable\":true}");
    js("var h = createContext({}); var ofScript = runInContext('var kept = 1; function called() { return 1 } this', h)");
    IS("Object.defineProperty(ofScript, 'kept', { value: 2, writable: true, enumerable: true, configurable: true }) === ofScript && runInContext('kept', h) * h.kept", "4");
    IS("Object.defineProperty(ofScript, 'called', { value: () => 3, writable: true, enumerable: true, configurable: true }) === ofScript && runInContext('called()', h) * h.called()", "9");
    IS("runInContext('function called() { return 5 } kept = 6; called() * kept', h) * h.kept", "180");
    IS("text([delete ofScript.kept, h.kept, runInContext('kept', h)])", "[false,null,6]");
    js("var o = createContext({})");
    IS("runInContext('Object.defineProperty(globalThis, \"x\", { value: 1, configurable: true }); JSON.stringify(Object.getOwnPropertyDescriptor(globalThis, \"x\"))', o)",
        "{\"value\":1,\"writable\":false,\"enumerable\":false,\"configurable\":true}");
    IS("text(Object.getOwnPropertyDescriptor(o, 'x'))", "{\"value\":1,\"writable\":false,\"enumerable\":false,\"configurable\":true}");
    IS("runInContext('Object.defineProperty(globalThis, \"g\", { get() { return 9 }, configurable: true }); g', o) * o.g", "81");
    IS("failure(() => runInContext('Object.defineProperty(globalThis, \"undefined\", { value: 1 })', o)).name", "TypeError");
    IS("runInContext('Array = 5; Array', o) * o.Array", "25");
    js("var inherits = createContext(Object.create({ p: 1 }))");
    IS("text(runInContext('[\"p\" in this, p, Reflect.has(this, \"p\")]', inherits))", "[false,1,false]");
}

static void whole_globals(void)
{
    js("var g = createContext(DONT_CONTEXTIFY)");
    CHECK(holds("isContext(g) && runInContext('globalThis', g) === g"));
    IS("text([runInContext('var x = 1; function f() {} ; x', g), g.x, typeof g.f, typeof g.Array])", "[1,1,\"function\",\"function\"]");
    IS("runInContext('Object.getOwnPropertyDescriptor(globalThis, \"x\").configurable', g)", "false");
    IS("new Script('x + 1').runInNewContext(g)", "2");
    IS("typeof new Script('globalThis').runInNewContext(DONT_CONTEXTIFY).Array", "function");
}

static void realms(void)
{
    js("var c = createContext({})");
    js("runInContext('let l = 1; var v = 2', c)");
    IS("runInNewContext('typeof l + typeof v', c)", "undefinednumber");
    js("var s = new Script('typeof count === \"undefined\" ? (count = 1) : ++count')");
    IS("text([s.runInContext(c), s.runInContext(c), s.runInContext(createContext({})), s.runInThisContext(), s.runInThisContext()])", "[1,2,1,1,2]");
    CHECK(holds("runInContext('(class A {})', c).constructor !== Function"));
    IS("String(runInContext('(function named(a) { return a })', c))", "function named(a) { return a }");
    js("var f; (() => { f = runInContext('var kept = 3; () => kept', createContext({})) })(); collect()");
    IS("f()", "3");
    js("var gone; (() => { const held = createContext({ big: 1 }); gone = new WeakRef(held); runInContext('var f = () => 1', held) })()");
    jobs();
    collect();
    IS("gone.deref()", "undefined");
}

static void shadow_realms_of_contexts(void)
{
    IS("runInNewContext('typeof ShadowRealm')", "function");
    IS("runInNewContext('new ShadowRealm().evaluate(\"6 * 7\")')", "42");
    CHECK(holds("(names => runInNewContext('new ShadowRealm()').evaluate(names) === runInNewContext(names))('Object.getOwnPropertyNames(globalThis).sort().join()')"));
    CHECK(holds("runInContext('new ShadowRealm()', createContext({ outer: 1 })).evaluate('typeof outer') === 'undefined'"));
    CHECK(holds("(wrapped => wrapped(20, 22) === 42)(runInNewContext('new ShadowRealm().evaluate(\"(a, b) => a + b\")'))"));
    js("var sealed = runInContext('new ShadowRealm()', createContext({}, { codeGeneration: { strings: false } }))");
    IS("String(failure(() => sealed.evaluate('1')))", "EvalError: Code generation from strings disallowed for this context");
    strings_mode = 1;
    IS("String(failure(() => runInNewContext('new ShadowRealm()').evaluate('1')))", "EvalError: Code generation from strings disallowed for this context");
    strings_mode = 0;
}

static void eval_is_named_without_node_vm(void)
{
    ctx->eval_internal = __JS_EvalInternal;
    lk_node_vm_name_sources(ctx);
    CHECK(holds("(0, eval)('(function a() { return new Error().stack })\\n//# sourceURL=one.js')().includes('at a (one.js:1:')"));
    CHECK(holds("new Function('return new Error().stack\\n//# sourceURL=a://b/c.ts')().includes('a://b/c.ts:3:')"));
    CHECK(holds("!(0, eval)('var t = `\\n//# sourceURL=no.js\\n`; new Error().stack').includes('no.js')"));
    CHECK(holds("(0, eval)('//# sourceURL=yes.js\\nvar t = `\\n//# sourceURL=no.js\\n`; new Error().stack').includes('yes.js:4:')"));
    CHECK(holds("(() => { const here = 1; return eval('here + 1\\n//# sourceURL=two.js') })() === 2"));
    CHECK(holds("['', '\\n', '\\r', '\\r//x', '\\u2028', '\\u2028//x', ' \\u2029'].every(end => (0, eval)('(() => new Error().stack)\\n//# sourceURL=ls.js' + end)().includes('(ls.js:1:'))"));
    CHECK(holds("!(0, eval)('(() => new Error().stack)\\n//# sourceURL=ls.js x')().includes('(ls.js:1:')"));
    CHECK(holds("['\\u00a0', '\\ufeff', '\\u2003', '\\u3000', '\\v', '\\f'].every(blank => (0, eval)('(() => new Error().stack)\\n//# sourceURL=sp.js' + blank)().includes('(sp.js:1:'))"));
    CHECK(holds("['\\u00a0', '\\ufeff', '\\u2003'].every(blank => !(0, eval)('(() => new Error().stack)\\n//# sourceURL=sp.js' + blank + 'x')().includes('sp.js'))"));
}

static void errors_of_scripts(void)
{
    js("var c = createContext({})");
    IS("top(failure(() => new Script('var a = 1;\\nvar b = %;', { filename: 'x.js' })), 5)", "x.js:2|var b = %;|        ^||SyntaxError: Unexpected token '%'");
    IS("top(failure(() => new Script('var a = 1;\\nvar b = %;', { filename: 'x.js', lineOffset: 10, columnOffset: 5 })), 3)", "x.js:12|var b = %;|        ^");
    IS("top(failure(() => new Script('  %', { columnOffset: 5 })), 3)", "evalmachine.<anonymous>:1|  %|  ^");
    IS("top(failure(() => new Script('1;\\n%', { lineOffset: -5 })), 3)", "evalmachine.<anonymous>:-3|%|^");
    IS("top(failure(() => new Script('\\u015f\\ud83d\\ude00 = %')), 1)", "evalmachine.<anonymous>:1");
    IS("top(failure(() => runInContext('\\n\\n\\tthrow new Error(\"q\")', c, { filename: 'y.js' })), 2)", "y.js:3|\tthrow new Error(\"q\")");
    IS("top(failure(() => runInContext('null.x', c, { filename: 'y.js', lineOffset: 3, columnOffset: 7 })), 2)", "y.js:4|null.x");
    IS("top(failure(() => runInContext('null.x', c, { filename: 'y.js', lineOffset: 3, columnOffset: 7 })), 6)", "y.js:4|null.x|    ^||TypeError: null is not an object (evaluating 'null.x')|    at y.js:4:12");
    CHECK(holds("top(failure(() => runInContext('null.x', c, { filename: 'y.js', displayErrors: false })), 1).startsWith('TypeError')"));
    IS("top(failure(() => runInThisContext('function foo(){\\n  null.x }\\nfoo()', { filename: 'z.js' })), 1)", "z.js:2");
    CHECK(holds("top(failure(() => runInContext('throw new Error(1)\\n//# sourceURL=hey.js', c, { filename: 'y.js' })), 9).includes('hey.js:1')"));
    IS("top(failure(() => runInContext('throw new Error(1)\\n//# sourceURL=hey.js', c, { filename: 'y.js' })), 2)", "y.js:1|throw new Error(1)");
    CHECK(holds("['q.js', '123', '0', '4294967295', 'a'].every(url => failure(() => (0, eval)('throw new Error(1)\\n//# sourceURL=' + url)).stack.includes(url + ':1:16'))"));
    CHECK(holds("!/\\beval\\b/.test(top(failure(() => runInContext('eval(\"\\\\nnull.x\")', c, { filename: 'y.js' })), 2))"));
    IS("failure(() => runInContext('throw 1', c))", "1");
    CHECK(holds("var e = failure(() => runInContext('null.x', c, 'a.js')); var before = e.stack; c.e = e; failure(() => runInContext('throw e', c, 'b.js')) === e && e.stack === before"));
    CHECK(holds("failure(() => runInContext('null.x', c)) instanceof TypeError === false && failure(() => runInContext('%', c)) instanceof SyntaxError"));
    IS("Error.prepareStackTrace = () => { throw 5 }; var e = failure(() => new Script('%%')); delete Error.prepareStackTrace; e.name", "SyntaxError");
}

static void option_errors(void)
{
    js("var c = createContext({}); var of = (options, run) => { var e = failure(() => run ? new Script('1').runInThisContext(options) : new Script('1', options)); return e.code + ' ' + e.message }");
    IS("of({ filename: 1 })", "ERR_INVALID_ARG_TYPE The \"options.filename\" property must be of type string. Received type number (1)");
    IS("of({ columnOffset: 1.5 })", "ERR_OUT_OF_RANGE The value of \"options.columnOffset\" is out of range. It must be an integer. Received 1.5");
    IS("of({ lineOffset: 2 ** 40 })", "ERR_OUT_OF_RANGE The value of \"options.lineOffset\" is out of range. It must be >= -2147483648 and <= 2147483647. Received 1_099_511_627_776");
    IS("of({ timeout: 0 })", "ERR_OUT_OF_RANGE The value of \"options.timeout\" is out of range. It must be >= 1 && <= 9223372036854776000. Received 0");
    IS("of({ timeout: NaN })", "ERR_OUT_OF_RANGE The value of \"options.timeout\" is out of range. It must be an integer. Received NaN");
    IS("of({ breakOnSigint: 'x' }, true)", "ERR_INVALID_ARG_TYPE The \"options.breakOnSigint\" property must be of type boolean. Received type string ('x')");
    IS("of({ cachedData: 's' })", "ERR_INVALID_ARG_TYPE The \"options.cachedData\" property must be an instance of Buffer, TypedArray, or DataView. Received type string ('s')");
    IS("of({ importModuleDynamically: 5 })", "ERR_INVALID_ARG_TYPE The \"options.importModuleDynamically\" property must be of type function. Received type number (5)");
    IS("of(null)", "ERR_INVALID_ARG_TYPE The \"options\" argument must be of type object. Received null");
    IS("failure(() => createContext(5)).message", "The \"context\" argument must be of type object. Received type number (5)");
    IS("failure(() => createContext({}, { codeGeneration: { strings: 1 } })).message", "The \"options.codeGeneration.strings\" property must be of type boolean. Received type number (1)");
    IS("failure(() => createContext({}, { microtaskMode: 'q' })).code", "ERR_INVALID_ARG_VALUE");
    IS("failure(() => new Script('1').runInContext({})).message", "The \"contextifiedObject\" argument must be an vm.Context");
    IS("failure(() => isContext(1)).message", "The \"object\" argument must be of type object. Received type number (1)");
    IS("failure(() => Script('1')).message", "Class constructor Script cannot be invoked without 'new'");
    IS("failure(() => Script.prototype.runInThisContext.call({})).message", "The argument 'this' must be a Script. Received {}");
    IS("failure(() => new Script('1', { get filename() { throw 7 } }))", "7");
}

static void spy_targets(void)
{
    js("var sandbox = Object.create({ inherited: 1 }); sandbox.own = 2; var c = createContext(sandbox); var g = runInContext('this', c)");
    JSValue global = lk_decode(js("g"));
    JSValue sandbox = lk_decode(js("sandbox"));
    static const char *const names[] = { "own", "inherited", "parseInt", "missing" };
    for (size_t i = 0; i < countof(names); i++) {
        JSAtom name = JS_NewAtom(ctx, names[i]);
        JSValue target = lk_node_vm_spy_target(ctx, global, name);
        if (i == 0)
            CHECK(lk_peek(target) == lk_peek(global));
        else if (i == 1)
            CHECK(lk_peek(target) == lk_peek(sandbox));
        else
            CHECK(lk_peek(target) != lk_peek(global) && lk_peek(target) != lk_peek(sandbox));
        JS_FreeValue(ctx, target);
        JSValue other = lk_node_vm_spy_target(ctx, sandbox, name);
        CHECK(lk_peek(other) == lk_peek(sandbox));
        JS_FreeValue(ctx, other);
        JS_FreeAtom(ctx, name);
    }
}

static void strings(void)
{
    IS("failure(() => runInContext('eval(\"1\")', createContext({}, { codeGeneration: { strings: false } }))).message", "Code generation from strings disallowed for this context");
    IS("failure(() => runInNewContext('new Function(\"1\")', {}, { contextCodeGeneration: { strings: false } })).name", "EvalError");
    IS("text([runInContext('(0, eval)(\"var made = 9; made\")', createContext({})), eval('1 + 1'), new Function('return 3')()])", "[9,2,3]");
    IS("runInContext('(function (a) { return eval(\"a + 1\") })(4)', createContext({}))", "5");
    strings_mode = 2;
    IS("failure(() => new Script('1')).name + failure(() => compileFunction('1')).name", "EvalErrorEvalError");
    strings_mode = 0;
}

static void time_limits(void)
{
    struct sigaction before;
    sigaction(SIGINT, NULL, &before);
    js("var c = createContext({ vm, sleep, interrupt, runInNewContext })");
    IS("var e = failure(() => runInContext('for (;;) {}', c, { timeout: 5 })); e.code + ' ' + e.message", "ERR_SCRIPT_EXECUTION_TIMEOUT Script execution timed out after 5ms");
    IS("failure(() => runInThisContext('try { for (;;) {} } catch { 1 } finally { 2 }', { timeout: 5 })).code", "ERR_SCRIPT_EXECUTION_TIMEOUT");
    IS("text([failure(() => runInContext('for (;;) {}', c, { timeout: 5 })) instanceof Error, failure(() => runInContext('1', c, { timeout: 'x' })) instanceof TypeError])", "[true,true]");
#ifndef FORCE_GC_AT_MALLOC
    IS("globalThis.thrown = 'var cleaned = 0, caught = 0; function* g() { try { yield } finally { cleaned++ } } for (;;) { const h = g(); h.next(); try { h.throw(1) } catch { caught++ } }', "
       "globalThis.seen = Array.from({ length: 40 }, () => { const e = failure(() => runInContext(thrown, c, { timeout: 2 })); return e.code !== 'ERR_SCRIPT_EXECUTION_TIMEOUT' || c.caught > c.cleaned ? 'wrong' : c.caught > 0 }), "
       "text([seen.includes('wrong'), seen.includes(true)])", "[false,true]");
#endif
    IS("failure(() => runInContext('for (;;) { try { for (const x of { [Symbol.iterator]: () => ({ next: () => ({ value: 1 }), return() { for (let i = 0; i < 5000; i++); throw 1 } }) }) throw 2 } catch (e) { } }', c, { timeout: 20 })).code", "ERR_SCRIPT_EXECUTION_TIMEOUT");
    IS("failure(() => runInContext('var digits = \"a\".repeat(1 << 20); for (;;) { try { JSON.rawJSON(digits) } catch { } }', c, { timeout: 20 })).code", "ERR_SCRIPT_EXECUTION_TIMEOUT");
    IS("runInContext('1 + 1', c, { timeout: 5000 })", "2");
    IS("runInContext('let r; try { runInNewContext(\"for (;;) {}\", {}, { timeout: 5 }) } catch (e) { r = e.code } r', c, { timeout: 50000 })", "ERR_SCRIPT_EXECUTION_TIMEOUT");
    IS("failure(() => runInContext('runInNewContext(\"for (;;) {}\", {}, { timeout: 50000 })', c, { timeout: 5 })).message", "Script execution timed out after 5ms");
    IS("failure(() => runInContext('try { runInNewContext(\"sleep(30)\", { sleep }, { timeout: 5 }) } catch {} for (;;) {}', c, { timeout: 20 })).message", "Script execution timed out after 20ms");
    IS("failure(() => runInContext('interrupt(); for (;;) {}', c, { breakOnSigint: true })).code", "ERR_SCRIPT_EXECUTION_INTERRUPTED");
    IS("runInContext('2', c, { breakOnSigint: true })", "2");
    JS_SetCanBlock(rt, true);
    js("globalThis.wait = 'Atomics.wait(new Int32Array(new SharedArrayBuffer(4)), 0, 0';");
    IS("failure(() => runInContext(wait + ')', c, { timeout: 5 })).code", "ERR_SCRIPT_EXECUTION_TIMEOUT");
    IS("runInContext(wait + ', 5)', c, { timeout: 5000 })", "timed-out");
    IS("failure(() => runInContext('runInNewContext(\"' + wait + ')\")', c, { timeout: 5 })).code", "ERR_SCRIPT_EXECUTION_TIMEOUT");
    JS_SetCanBlock(rt, false);
    CHECK(rt->atomics_wake_at == 0);
    struct sigaction after;
    sigaction(SIGINT, NULL, &after);
    CHECK(after.sa_handler == before.sa_handler);
    CHECK(rt->interrupt_handler == error_on_interrupt);
    CHECK(signals == 0);
}

#ifndef FORCE_GC_AT_MALLOC
static int ends;

/// As `worker.terminate()` of another thread. Without a number the time of the run passes while the script unwinds, with one it has passed before.
static LkValue end_everything(JSContext *context, LkCallFrame *frame)
{
    bool is_late = frame->argc;
    ends++;
    if (is_late)
        sleep_for(context, frame);
    JSC__VM__notifyNeedTermination(rt);
    if (is_late)
        return LK_UNDEFINED;
    CHECK(Bun__RETURN_IF_EXCEPTION(context));
    nanosleep(&(struct timespec){ .tv_nsec = 240000000 }, NULL);
    return LK_EMPTY;
}
#endif

/// A `timeout` or a SIGINT ends its run and nothing else: whoever asks for the end of everything gets it, also when the time of the run passes just then.
static void a_run_takes_no_stop_that_is_not_its_own(void)
{
#ifndef FORCE_GC_AT_MALLOC
    static const char *const runs[] = {
        "runInContext('end()', c, { timeout: 200 })",
        "runInContext('end(240)', c, { timeout: 200 })",
        "runInContext('interrupt(); end()', c, { breakOnSigint: true })",
        "runInContext('try { runInContext(\"end()\", other, { timeout: 180 }) } catch { said.push(1) } said.push(2)', c, { timeout: 200 })",
        "runInNewContext('Promise.resolve().then(() => end())', { end }, { timeout: 200, microtaskMode: 'afterEvaluate' })",
    };
    give("end", lk_own(ctx, lk_new_host_function(ctx, "end", 1, end_everything, false)));
    js("var said = [], c = createContext({ end, said, interrupt, runInContext, other: createContext({ end, sleep, interrupt }) })");
    for (int i = 0; i < countof(runs); i++) {
        char source[400];
        snprintf(source, sizeof(source), "for (;;) { said.length = 0; try { %s } catch (e) { said.push(e.code) } finally { said.push('finally') } }", runs[i]);
        ends = 0;
        CHECK(js(source) == LK_EMPTY && JSC__JSGlobalObject__hasPendingTerminationException(ctx) && ends == 1);
        if (i % 2)
            Bun__GlobalObject__clearExceptionsForExit(ctx);
        else
            JSGlobalObject__clearTerminationException(ctx);
        CHECK(!JS_HasException(ctx));
        IS("said.join()", "");
        IS("failure(() => runInContext('for (;;) {}', c, { timeout: 5 })).code", "ERR_SCRIPT_EXECUTION_TIMEOUT");
    }
    js("var both = (outer, inner, code) => { said.length = 0; const e = failure(() => runInContext(`try { runInContext(${JSON.stringify(code)}, other, { timeout: ${inner} }) } catch (e) { said[0] = e.message } for (;;) {}`, c, outer)); return said.concat(e.message).join() }");
    IS("both({ timeout: 10 }, 20, 'sleep(40); for (;;) {}')", "Script execution timed out after 10ms");
    IS("both({ timeout: 400 }, 10, 'for (;;) {}')", "Script execution timed out after 10ms,Script execution timed out after 400ms");
    IS("both({ breakOnSigint: true }, 10, 'interrupt(); sleep(40); for (;;) {}')", "Script execution was interrupted by `SIGINT`");
    js("delete globalThis.end; delete globalThis.both; delete globalThis.said");
#endif
}

static int told;

/// As the host does for the listeners of an event: it goes on with the next one when the stop has ended one.
static LkValue tell_all(JSContext *context, LkCallFrame *frame)
{
    LkValue none[1];
    ErrorArguments arguments = { none, 0 };
    for (int i = 0; i < frame->argc; i++) {
        bool is_stopped = false;
        told++;
        JSC__JSObject__callOrReport(frame->argv[i], context, LK_UNDEFINED, &arguments, &is_stopped);
        if (JS_HasException(context))
            CHECK(!"the host has an exception left");
    }
    return LK_UNDEFINED;
}

/// The stop of a `timeout` ends the scripts of the run. A function of the host that takes it finishes its work, and nothing of the script runs behind it.
static void a_host_finishes_its_work_behind_a_stop(void)
{
#ifndef FORCE_GC_AT_MALLOC
    static const struct { const char *code, *said; } runs[] = {
        { "tell(hang, first, second); said.push('behind')", "first,second" },
        { "tell(hang, first, hang, second); said.push('behind')", "first,second" },
        { "tell(hang, long, second); said.push('behind')", "second" },
        { "tell(() => { tell(hang, first); said.push('behind') }, second)", "first,second" },
        { "tell(() => { try { hang() } finally { said.push('finally') } }, first)", "first" },
        { "tell(hang, () => { try { throw 1 } catch { said.push('caught') } finally { said.push('finally') } })", "caught,finally" },
        { "tell(hang, () => [2, 1].sort().map(String).forEach((x) => said.push(x)))", "1,2" },
        { "tell(hang, () => { runInContext('said.push(3)', other) }, second)", "3,second" },
        { "tell(hang, () => { try { runInContext('for (;;) {}', other, { timeout: 5 }) } catch (e) { said.push(e.code) } }, second)", "second" },
        { "[1, 2, 3].forEach(() => tell(hang, first))", "first" },
        { "own(hang, first); said.push('behind')", "first,own" },
        { "own(() => own(hang), first); said.push('behind')", "own,first,own" },
        { "for (;;) { tell(hang); said.push('behind') }", "" },
        { "for (;;) try { tell(hang) } catch { said.push('caught') } finally { said.push('finally') }", "" },
        { "tell(hang, () => { for (;;) { try { for (const x of { [Symbol.iterator]: () => ({ next: () => ({ value: 1 }), return() { for (let i = 0; i < 5000; i++); throw 1 } }) }) throw 2 } catch (e) { } } }, second)", "second" },
        { "tell(hang, function deep() { deep() }, second)", "second" },
        { "const f = () => tell(f, f); f(); for (;;);", "" },
        { "const f = () => { try { tell(hang, f, f) } catch { said.push('caught') } }; f(); for (;;);", "" },
        { "const f = () => { try { runInContext('for (;;) {}', other, { timeout: 1 }) } catch { } tell(f, f) }; f(); for (;;);", "" },
        { "const f = () => { try { runInContext('const f = () => tell(f, f); f()', other, { timeout: 1 }) } catch { } tell(f, f) }; f(); for (;;);", "" },
        { "const f = async () => { tell(f, f); await 1 }; f(); for (;;);", "" },
        { "tell(hang, first, second); said.push('behind')", "first,second" },
    };
    static const char job[] = "const f = () => tell(f, f); Promise.resolve().then(f).then(f); Promise.resolve().then(() => { for (;;); }); f()";
    give("tell", lk_own(ctx, lk_new_host_function(ctx, "tell", 0, tell_all, false)));
    js("var said = [], c = createContext({ tell, said, runInContext, other: createContext({ said, tell }) });"
       "runInContext('var hang = () => { for (;;); }, first = () => { for (let i = 0; i < 100; i++) isNaN(i); said.push(\"first\") }, second = () => said.push(\"second\"), long = () => { for (let i = 0; i < 20000; i++); said.push(\"long\") }', c)");
    js("c.own = (...all) => { tell(...all); const own = 'own'; said.push(own) }");
    JS_GetFunctionBytecode(lk_decode(js("c.own")))->is_builtin = true;
    for (int i = 0; i < countof(runs); i++) {
        give("code", lk_own(ctx, JS_NewString(ctx, runs[i].code)));
        IS("said.length = 0; failure(() => runInContext('{' + code + '}', c, { timeout: 30 })).code", "ERR_SCRIPT_EXECUTION_TIMEOUT");
        IS("said.join()", runs[i].said);
        IS("(() => { let n = 0; for (let i = 0; i < 30000; i++) n++; return n })()", "30000");
        CHECK(!rt->asks_again && ctx->interrupt_counter > 0);
    }
    give("code", lk_own(ctx, JS_NewString(ctx, job)));
    IS("failure(() => runInNewContext(code, { tell }, { timeout: 30, microtaskMode: 'afterEvaluate' })).code", "ERR_SCRIPT_EXECUTION_TIMEOUT");
    told = 0;
    IS("failure(() => runInContext('const one = () => { for (;;); }, all = Array(300).fill(one); tell(...all)', c, { timeout: 30 })).code", "ERR_SCRIPT_EXECUTION_TIMEOUT");
    CHECK(told == 300);
    js("delete globalThis.tell; delete globalThis.code; delete globalThis.said");
#endif
}

static void own_queue(void)
{
    js("var c = createContext({ order: [] }, { microtaskMode: 'afterEvaluate' }); Promise.resolve().then(() => c.order.push('outside'))");
    IS("runInContext('Promise.resolve().then(() => order.push(1)).then(() => order.push(2)); order.push(0)', c); text(c.order)", "[0,1,2]");
    IS("failure(() => runInContext('Promise.resolve().then(() => { for (;;) {} }); 1', c, { timeout: 5 })).code", "ERR_SCRIPT_EXECUTION_TIMEOUT");
    jobs();
    IS("text(c.order)", "[0,1,2,\"outside\"]");

    js("var after = code => { const seen = [], own = createContext({ seen }, { microtaskMode: 'afterEvaluate' });"
       "  const { code: said } = failure(() => runInContext(code, own, { timeout: 30 }));"
       "  runInContext('Promise.resolve().then(() => seen.push(\"job\")); seen.push(\"next run\")', own); return said.at(-1) + seen.join() }");
    IS("after('Promise.resolve().then(() => { seen.push(1); for (;;); }); Promise.resolve().then(() => seen.push(2)); Promise.resolve().then(() => seen.push(3))')",
       "T1,next run,job");
    IS("after('(async () => { await 0; seen.push(1); for (;;); })(); (async () => { await 0; seen.push(2) })()')", "T1,next run,job");
    IS("after('Promise.resolve().then(() => seen.push(1)); Promise.resolve().then(() => seen.push(2)); for (;;);')", "Tnext run,1,2,job");

    js("var ticks = 'Promise.resolve().finally(() => {}).then(() => order.push(\"finally\")); { let c = Promise.resolve(); for (let i = 1; i < 6; i++) c = c.then(() => order.push(i)) }';"
       "var f = createContext({ order: [] }, { microtaskMode: 'afterEvaluate' }); runInContext(ticks, f); var g = createContext({ order: [] }); runInContext(ticks, g)");
    jobs();
    IS("text(f.order)", "[1,2,3,\"finally\",4,5]");
    IS("text(g.order)", "[1,\"finally\",2,3,4,5]");

    js("var seen = []; var d = createContext({}, { microtaskMode: 'afterEvaluate' });"
       "var inner = runInContext('Promise.resolve(1)', d); (async () => { await inner; seen.push('outer') })()");
    jobs();
    IS("text(seen)", "[]");
    js("runInContext('', d)");
    jobs();
    IS("text(seen)", "[\"outer\"]");

    js("var release; d.wait = new Promise(resolve => { release = resolve }); d.seen = seen;"
       "runInContext('wait.then(() => seen.push(\"then\")); (async () => { await wait; seen.push(\"await\") })()', d); release()");
    jobs();
    IS("text(seen)", "[\"outer\"]");
    js("runInContext('', d)");
    IS("text(seen)", "[\"outer\",\"then\",\"await\"]");

    js("seen.length = 0; d.wait = new Promise(resolve => { release = resolve });"
       "runInContext('wait.then(new Proxy(() => seen.push(\"proxy\"), {})); wait.then(seen.push.bind(seen, \"bound host\"));"
       "wait.then((() => seen.push(\"bound\")).bind().bind()); (async function* () { await wait; seen.push(\"generator\"); yield 1 })().next()', d); release()");
    jobs();
    IS("text(seen)", "[\"bound host\",null]");
    js("runInContext('', d)");
    IS("text(seen)", "[\"bound host\",null,\"proxy\",\"bound\",\"generator\"]");

    js("var revocable = Proxy.revocable(() => 0, {}); revocable.revoke(); var refused; Promise.resolve().then(revocable.proxy).catch(e => { refused = e.name })");
    jobs();
    IS("refused", "TypeError");

    js("runInContext('Promise.resolve().then(() => seen.push(\"never\"))', createContext({ seen }, { microtaskMode: 'afterEvaluate' }));"
       "var e = createContext({ seen }, { microtaskMode: 'afterEvaluate' }); runInContext('var p = Promise.resolve()', e); e.p.then(() => 0); e = null");
    jobs();
}

static void imports_with_an_own_queue(void)
{
    js("var ns = { namespace: 1 }; var open = importModuleDynamically => [createContext({ out: [] }, { microtaskMode: 'afterEvaluate' }), { importModuleDynamically }]");
    js("var [c, options] = open(async () => ns); runInContext('import(\"x\").then(v => out.push(v))', c, options)");
    CHECK(holds("c.out[0] === ns"));

    js("var [c, options] = open(() => Promise.reject('no')); runInContext('() => { import(\"x\").catch(e => out.push(e)) }', c, options)()");
    jobs();
    IS("text(c.out)", "[]");
    js("runInContext('', c)");
    IS("text(c.out)", "[\"no\"]");

    js("var [c, options] = open(name => name === 'b' ? ns : Promise.reject(name)); runInContext('() => { for (const n of \"abc\") import(n).catch(() => 0).then(() => out.push(n)) }', c, options)()");
    jobs();
    js("runInContext('', c)");
    IS("text(c.out)", "[\"a\",\"b\",\"c\"]");

    js("var asked = 0; var [c, options] = open(async () => ({ get namespace() { asked++ } })); runInContext('import(\"x\")', c, options)");
    jobs();
    js("runInContext('', c)");
    IS("asked", "0");

    js("var [c, options] = open(() => {}); runInContext('import(\"x\").catch(e => out.push(e instanceof Error, e.code))', c, options)");
    js("runInContext('() => { import(\"x\").catch(e => out.push(e instanceof Error, e.code)) }', c, options)()");
    jobs();
    js("runInContext('', c)");
    IS("text(c.out)", "[true,\"ERR_VM_MODULE_NOT_MODULE\",true,\"ERR_VM_MODULE_NOT_MODULE\"]");

    js("var settle; var [c, options] = open(() => new Promise(resolve => { settle = resolve })); c.settle = v => settle(v); var got; runInContext('() => { const p = import(\"x\"); Promise.resolve().then(() => settle(1)); return p }', c, options)().then(v => { got = v }); runInContext('', c)");
    jobs();
    IS("got", "1");
    js("got = undefined; var give = runInContext('f => f(2)', c); runInContext('() => import(\"x\")', c, options)().then(v => { got = v }); give(settle)");
    jobs();
    IS("got", "2");

    js("got = undefined; runInThisContext('import(\"x\")', { importModuleDynamically: () => { const p = Promise.resolve(3); p.then = Promise.prototype.then; Object.defineProperty(p, 'constructor', { get() { throw 'asked' } }); return p } }).catch(e => { got = e })");
    jobs();
    IS("got", "asked");
    js("var lazy = runInNewContext('Promise.prototype.then = resolve => resolve(1); Promise.resolve()'); var out; runInThisContext('import(\"x\")', { importModuleDynamically: () => lazy }).then(v => { out = v })");
    jobs();
    IS("out", "1");
    js("var plain = runInNewContext('Promise.resolve(2)'); runInThisContext('import(\"x\")', { importModuleDynamically: () => plain }).then(v => { out = v })");
    jobs();
    IS("out", "2");
}

static void errors_without_frames(void)
{
    js("var c = createContext({}); runInContext('Error.stackTraceLimit = 0', c)");
    IS("var e = failure(() => compileFunction('a b', [], { parsingContext: c, filename: 'plugin.js' })); e.stack === 'plugin.js:1\\na b\\n  ^\\n\\nSyntaxError: ' + e.message", "true");
    js("var out = []; runInContext('import(\"x\")', c).catch(e => out.push(e.stack)); runInContext('eval', c)('import(\"x\")').catch(e => out.push(e.stack))");
    jobs();
    IS("text(out)", "[\"TypeError: A dynamic import callback was not specified.\",\"Error: Could not import the module 'x'.\"]");
    js("out = []; var missing = e => out.push(e.code); runInNewContext('Promise.resolve(\\'import(\"x\")\\').then(eval)').catch(missing); runInNewContext('Promise.resolve(\\'eval(\\\\\\'import(1)\\\\\\')\\').then(eval)').catch(missing)");
    IS("top(failure(() => new Script('f()').runInContext(Object.assign(createContext({}), { f: runInContext('eval', createContext({}))('() => { throw new Error(1) }\\n//# sourceURL=out.js') }))), 1)", "out.js:1");
    js("runInContext('eval', c)('() => import(\"y\")')().catch(e => out.push(e.message)); runInContext('Function', c)('return import(\"z\")')().catch(e => out.push(e.message))");
    jobs();
    IS("text(out.sort())", "[\"Could not import the module 'y'.\",\"Could not import the module 'z'.\",\"ERR_VM_DYNAMIC_IMPORT_CALLBACK_MISSING\",\"ERR_VM_DYNAMIC_IMPORT_CALLBACK_MISSING\"]");
    js("out = []; var asking = createContext({}, { importModuleDynamically: () => ({ namespace: 1 }) }); for (const run of [() => runInContext('eval', asking)('import(\"x\")'), () => runInContext('Function', asking)('return import(\"x\")')(), () => runInContext('eval', asking)('eval(\"import(1)\")')]) run().then(v => out.push(v), e => out.push(e.message))");
    js("runInContext('Promise.resolve(\\'import(\"x\")\\').then(eval)', asking).then(v => out.push(v))");
    jobs();
    IS("text(out.sort())", "[1,\"Could not import the module '1'.\",\"Could not import the module 'x'.\",\"Could not import the module 'x'.\"]");
    js("out = []; runInNewContext('delete Error.stackTraceLimit; import(\"x\")').catch(e => out.push(e.code, 'stack' in e))");
    js("runInNewContext('import(\"x\")', {}, { importModuleDynamically() {} }).catch(e => out.push(e.stack.split('\\n')[0]))");
    jobs();
    IS("text(out)", "[\"ERR_VM_DYNAMIC_IMPORT_CALLBACK_MISSING\",false,\"Error: Provided module is not an instance of Module\"]");
}

static void functions(void)
{
    IS("var f = compileFunction('return a+b', ['a', 'b']); text([f(1, 2), String(f), f.name, f.length])", "[3,\"function (a, b) {\\nreturn a+b\\n}\",\"\",2]");
    IS("compileFunction('return a+b', [], { contextExtensions: [{ a: 1 }, { b: 5, a: 7 }] })()", "12");
    js("var c = createContext({ a: 10 })");
    IS("text([compileFunction('return a', [], { parsingContext: c })(), compileFunction('return Array', [], { parsingContext: c })() === Array])", "[10,false]");
    IS("top(failure(() => compileFunction('1;\\n%%', [], { filename: 'f.js' })), 3)", "f.js:2|%%|^");
    IS("top(failure(() => compileFunction('1;\\n%%', [], { filename: 'f.js', lineOffset: 5 })), 3)", "f.js:7|%%|^");
    IS("top(failure(() => compileFunction('1;\\n%%', [], { lineOffset: -5 })), 3)", ":-3|%%|^");
    IS("top(failure(() => compileFunction('});(function(){')), 5)", ":1|});(function(){|^||SyntaxError: Unexpected token '}'");
    IS("failure(() => compileFunction('});(function(){', [], { contextExtensions: [{}] })).name", "SyntaxError");
    IS("failure(() => compileFunction('', ['a){}, function(b'])).name", "SyntaxError");
    IS("failure(() => compileFunction('if (1) {')).name", "SyntaxError");
    IS("top(failure(() => compileFunction('return 1', ['a', '%'])), 3)", ":1|(function (a, %) {|              ^");
    IS("top(failure(() => compileFunction('\\nthrow new Error(1)', [], { filename: 'f.js' })()), 2)", "Error: 1|    at <anonymous> (f.js:3:16)");
    js("var shownBy = (text, options) => top(failure(() => runInContext('f()', Object.assign(createContext({}), { f: compileFunction(text, [], options) }))), 2)");
    IS("shownBy('throw new Error(1)\\n// second')", "evalmachine.<anonymous>:2|throw new Error(1)");
    IS("shownBy('let a;\\na.b.c\\n// third', { filename: 'n.js' })", "n.js:3|a.b.c");
    IS("shownBy('throw new Error(1)\\n// second', { filename: 'n.js', lineOffset: 4 })", "n.js:5|throw new Error(1)");
    CHECK(holds("failure(() => compileFunction('%', [], { parsingContext: c })) instanceof SyntaxError === false"));
    IS("failure(() => compileFunction(1)).message", "The \"code\" argument must be of type string. Received type number (1)");
    IS("failure(() => compileFunction('1', 5)).message", "The \"params\" argument must be an instance of Array. Received type number (5)");
    IS("failure(() => compileFunction('1', [5])).message", "The \"params\" argument must be of type Array<string>. Received an instance of Array");
    IS("failure(() => compileFunction('1', [], { parsingContext: {} })).message", "The \"options.parsingContext\" property must be an instance of Context. Received an instance of Object");
    IS("failure(() => compileFunction('1', [], { contextExtensions: [1] })).message", "The \"options.contextExtensions[0]\" property must be of type object. Received type number (1)");
    IS("compileFunction('return \"\\u015f\\ud83d\\ude00\"', ['\\u0131'])()", "\xc5\x9f\xf0\x9f\x98\x80");
    js("var reads = 0, changing = ['x']; Object.defineProperty(changing, 0, { get() { return 'ab'[reads++] } })");
    IS("compileFunction('return typeof a + typeof b', changing)(1)", "numberundefined");
    IS("var params = ['a']; compileFunction('return typeof a + typeof b', params, { get filename() { params[0] = 'b'; return 'f' } })(1)", "numberundefined");
    IS("failure(() => compileFunction('', Object.assign([], { length: 2 ** 30 }))).code", "ERR_INVALID_ARG_TYPE");
    js("var first, survivor, fresh = [0]; Object.defineProperty(fresh, 0, { get() { const made = {}; if (!first) first = new WeakRef(made); return made } })");
    js("compileFunction('', [], { contextExtensions: fresh, get importModuleDynamically() { collect(); survivor = first.deref() } })");
    CHECK(holds("first !== undefined && survivor === undefined"));
    IS("failure(() => compileFunction('1', [], { contextExtensions: [{}, 'x'.repeat(2)] })).code", "ERR_INVALID_ARG_TYPE");
}

static void cached_data(void)
{
    js("var s = new Script('1+1', { produceCachedData: true }); var d = s.cachedData");
    CHECK(holds("s.cachedDataProduced && s.cachedDataRejected === undefined && d === s.cachedData && d.length > 16"));
    CHECK(holds("new Script('1+1', { cachedData: d }).cachedDataRejected === false && new Script('1+1', { cachedData: s.createCachedData() }).cachedDataRejected === false"));
    CHECK(holds("new Script('1+2', { cachedData: d }).cachedDataRejected && new Script('1+1', { cachedData: d.subarray(1) }).cachedDataRejected && new Script('1', { cachedData: new Uint8Array(0) }).cachedDataRejected"));
    CHECK(holds("d[20] ^= 1; new Script('1+1', { cachedData: d }).cachedDataRejected"));
    CHECK(holds("new Script('1').cachedData === undefined && new Script('1').cachedDataProduced === false"));
    IS("text([new Script('1\\n//# sourceMappingURL=a.map').sourceMapURL, new Script('\"//# sourceMappingURL=b.map\"').sourceMapURL])", "[\"a.map\",null]");
    js("var f = compileFunction('return 1', [], { produceCachedData: true })");
    CHECK(holds("f.cachedDataProduced && compileFunction('return 1', [], { cachedData: f.cachedData }).cachedDataRejected === false && compileFunction('return 2', [], { cachedData: f.cachedData }).cachedDataRejected"));
    CHECK(holds("new Script('(function () {\\nreturn 1\\n})', { cachedData: f.cachedData }).cachedDataRejected"));
    js("var kept = new Script('1+1').createCachedData()");
    CHECK(holds("new Script('1+1', { cachedData: kept, get importModuleDynamically() { kept.fill(0) } }).cachedDataRejected === false && kept[0] === 0 && kept[20] === 0"));
    js("var held = compileFunction('return 1', [], { produceCachedData: true }).cachedData");
    CHECK(holds("compileFunction('return 1', [], { cachedData: held, get parsingContext() { held.fill(0) } }).cachedDataRejected === false && held[20] === 0"));
    CHECK(holds("var moved = new Script('1').createCachedData(); moved.buffer.transfer(); new Script('1', { cachedData: moved }).cachedDataRejected"));
    js("var both = new Script('1+1', { cachedData: new Script('1+1').createCachedData(), produceCachedData: true }), alone = new Script('1+1', { produceCachedData: true })");
    IS("text([both.cachedDataProduced, both.cachedData instanceof Uint8Array, both.cachedDataProduced])", "[false,true,true]");
    IS("text([alone.cachedDataProduced, alone.cachedData instanceof Uint8Array, alone.cachedDataProduced])", "[true,true,true]");
}

static void imports(void)
{
    js("var seen = []; var hook = (...all) => { seen.push(all); return { ns: 1 } }; var c = createContext({}); var out = {}; var keep = name => [v => out[name] = v, e => out[name] = e.code ?? e.message ?? e]");
    js("var script = new Script('import(\"x\", { with: { type: \"json\" } })', { importModuleDynamically: hook }); script.runInThisContext().then(...keep('a'))");
    js("runInContext('import(\"y\")', c, { importModuleDynamically: async () => ({ of: 'promise' }) }).then(...keep('b'))");
    js("runInThisContext('import(\"z\")').then(...keep('c')); runInContext('import(\"z\")', c).then(...keep('d'))");
    js("runInThisContext('import(\"z\")', { importModuleDynamically: USE_MAIN_CONTEXT_DEFAULT_LOADER }).then(...keep('e'))");
    js("runInThisContext('import(\"z\")', { importModuleDynamically() { throw new Error('no') } }).then(...keep('f'))");
    js("runInThisContext('import(\"z\")', { importModuleDynamically() { return { namespace: 4 } } }).then(...keep('g'))");
    js("runInThisContext('import(\"z\")', { importModuleDynamically() {} }).then(...keep('h'))");
    js("runInThisContext('eval(\"import(1)\")', { importModuleDynamically: s => 'eval ' + s }).then(...keep('i'))");
    js("new Function('return import(\"z\")')().then(...keep('j'))");
    js("var fn = compileFunction('return import(\"z\")', [], { importModuleDynamically: (s, owner) => owner === fn }); fn().then(...keep('k'))");
    js("c.hostFunction = Function; runInContext('hostFunction(\"return import(2)\")', c, { importModuleDynamically: s => 'host ' + s })().then(...keep('l'))");
    collect();
    jobs();
    IS("text(out)", "{\"c\":\"ERR_VM_DYNAMIC_IMPORT_CALLBACK_MISSING\",\"d\":\"ERR_VM_DYNAMIC_IMPORT_CALLBACK_MISSING\",\"e\":\"default loader\",\"f\":\"no\",\"j\":\"default loader\",\"a\":{\"ns\":1},\"b\":{\"of\":\"promise\"},\"g\":4,\"h\":\"ERR_VM_MODULE_NOT_MODULE\",\"i\":\"eval 1\",\"k\":true,\"l\":\"host 2\"}");
    CHECK(holds("seen[0].length === 4 && seen[0][0] === 'x' && seen[0][1] === script && seen[0][2].type === 'json' && seen[0][3] === 'evaluation'"));
    js("var weak; (() => { const holder = {}; holder.script = new Script('1', { importModuleDynamically: () => holder }); weak = new WeakRef(holder) })()");
    jobs();
    collect();
    IS("weak.deref()", "undefined");
    js("var then = Object.getOwnPropertyDescriptor(Promise.prototype, 'then')");
    js("then.value.call(runInThisContext('import(\"z\")', { importModuleDynamically() { const made = Promise.resolve({ k: 1 }); Object.defineProperty(Promise.prototype, 'then', { get() { throw 'replaced' }, configurable: true }); return made } }), ...keep('then'))");
    jobs();
    js("Object.defineProperty(Promise.prototype, 'then', then)");
    IS("text(out.then)", "{\"k\":1}");
    js("runInThisContext('import(\"z\")', { importModuleDynamically: () => Object.defineProperty(Promise.resolve({ k: 2 }), 'then', { get() { throw 'own' } }) }).then(...keep('own'))");
    jobs();
    IS("out.own", "own");
    js("var kinds = { value: () => 1, promise: () => Promise.resolve(1), nothing() {}, rejected: () => Promise.reject(2), throws() { throw 3 }, thenable: () => ({ then(r, j) { j(4) } }) }; var counts = {}");
    js("for (const name in kinds) (async () => { let n = 0, end; runInThisContext('import(\"z\")', { importModuleDynamically: kinds[name] }).then(v => end = 'ok ' + v, e => end = 'error ' + (e.code ?? e)); while (!end) { await 0; n++ } counts[name] = n + ' ' + end })()");
    jobs();
    IS("text(counts)", "{\"throws\":\"1 error 3\",\"value\":\"3 ok 1\",\"promise\":\"3 ok 1\",\"nothing\":\"3 error ERR_VM_MODULE_NOT_MODULE\",\"rejected\":\"3 error 2\",\"thenable\":\"4 error 4\"}");
    js("var log = []; runInThisContext('log.push(1); import(\"x\\\\0y\"); log.push(3)', { importModuleDynamically(name) { log.push(name); return {} } })");
    IS("text(log)", "[1,\"x\\u0000y\",3]");
    IS("failure(() => runInNewContext('import({ toString() { for (;;); } })', {}, { timeout: 5 })).code", "ERR_SCRIPT_EXECUTION_TIMEOUT");
}

static const char module_prelude[] =
    "var { Module, kLinked, kEvaluated, kErrored } = vm;\n"
    "var source = (text, options = {}) => { var wrapper = { get status() { return this.native.getStatus() }, get namespace() { return this.native.getNamespace() }, get error() { return this.native.getError() } };\n"
    "  wrapper.native = new Module(options.identifier ?? 'm.js', options.context, text, options.lineOffset ?? 0, options.columnOffset ?? 0, options.cachedData, options.meta, wrapper, options.importer);\n"
    "  return wrapper };\n"
    "var synthetic = (names, steps, context) => { var wrapper = { get status() { return this.native.getStatus() } }; wrapper.native = new Module('s', context, names, steps, wrapper); wrapper.native.instantiate(); return wrapper };\n"
    "var link = (module, ...others) => { module.native.link(module.native.createModuleRecord().map(r => r.specifier), others.map(m => m.native)); return module };\n"
    "var linked = (module, ...others) => { link(module, ...others).native.instantiate(); return module };\n";

static void modules(void)
{
    CHECK(js(module_prelude) != LK_EMPTY);
    IS("var a = source('export let x = 1; export function up() { x++ }'); a.status", "unlinked");
    IS("failure(() => a.native.instantiate()).code + failure(() => a.namespace).code + failure(() => a.native.evaluate()).code", "ERR_VM_MODULE_LINK_FAILUREERR_VM_MODULE_STATUSERR_VM_MODULE_STATUS");
    js("var b = source('import { x, up } from \"a\"; import * as all from \"a\" with { type: \"js\" }; up(); export default x + all.x; export * as again from \"a\"; export * from \"a\"')");
    IS("text(b.native.createModuleRecord())", "[{\"specifier\":\"a\",\"attributes\":{},\"phase\":\"evaluation\"},{\"specifier\":\"a\",\"attributes\":{\"type\":\"js\"},\"phase\":\"evaluation\"}]");
    IS("failure(() => link(b)).code", "ERR_INVALID_ARG_VALUE");
    IS("link(b, a, a); link(a); b.native.instantiate(); a.status + b.status", "linkedlinked");
    IS("var p = b.native.evaluate(); a.status + b.status + text([b.namespace.default, b.namespace.x, b.namespace.again.x, a.namespace.x])", "evaluatedevaluated[4,2,2,2]");
    CHECK(holds("p instanceof Promise && b.native.evaluate() === p && Object.prototype.toString.call(b.namespace) === '[object Module]'"));
    IS("var e = failure(() => source('export %')); e.name", "SyntaxError");
    js("var bad = linked(source('\\nthrow new Error(\"boom\")', { identifier: 'bad.mjs', lineOffset: 4 }))");
    IS("var e = failure(() => bad.native.evaluate()); bad.status + e.message + (failure(() => bad.native.evaluate()) === e) + (bad.error === e)", "erroredboomtruetrue");
    CHECK(holds("e.stack.includes('bad.mjs:6') && !e.stack.includes('\\x01')"));
    js("var needs = source('import { nothing } from \"a\"')");
    IS("failure(() => linked(needs, a)).name + needs.status", "SyntaxErrorunlinked");
    js("var gives = linked(source('export var nothing = 5'))");
    IS("linked(needs, gives); needs.native.evaluate(); needs.status + gives.status", "evaluatedevaluated");
    IS("failure(() => needs.native.link([], [])).code", "ERR_VM_MODULE_STATUS");
    IS("var hole = source('import \"q\"'); failure(() => hole.native.link(['q'], [{}])).code", "ERR_INVALID_THIS");
    IS("hole.native.link([], []); failure(() => hole.native.instantiate()).message", "request for 'q' is not in cache");
    IS("failure(() => Module.prototype.getStatus.call({})).message", "This function must be called on a SourceTextModule or SyntheticModule");
}

/// The chain of 300 modules is linked by a function that calls itself. Without optimization and with the address sanitizer each step takes more than
/// 3 KB on arm64, so 1 MB is not enough there.
static void module_cycles(void)
{
    js("var one = source('import { two } from \"two\"; export var one = 1; export var seen = () => two'), two = source('import { one } from \"one\"; export var two = 2; export var early = one')");
    js("link(one, two); link(two, one); one.native.instantiate(); one.native.evaluate()");
    IS("text([one.namespace.seen(), two.namespace.early === undefined, two.status])", "[2,true,\"evaluated\"]");
    js("var self = source('import * as me from \"self\"; export var v = 1; export var keys = Object.keys(me).join()'); linked(self, self).native.evaluate()");
    IS("self.namespace.keys", "keys,v");
    size_t limit = rt->stack_size;
    JS_SetMaxStackSize(rt, 4 << 20);
    js("var last = linked(source('export var depth = 0')); for (var i = 0; i < 300; i++) { var next = source('import { depth as d } from \"x\"; export var depth = d + 1'); link(next, last); last = next } last.native.instantiate(); last.native.evaluate()");
    IS("last.namespace.depth", "300");
    JS_SetMaxStackSize(rt, limit);
}

static void module_contexts(void)
{
    js("var c = createContext({ given: 7 }); var m = linked(source('export var v = given; globalThis.set = import.meta.url; export var array = []', { context: c, identifier: 'in.mjs', meta(meta, module) { meta.url = 'u:' + (module === m) } }))");
    IS("m.native.evaluate(); text([m.namespace.v, c.set, m.namespace.array instanceof Array])", "[7,\"u:true\",false]");
    js("var plain = linked(source('export var meta = () => import.meta')); plain.native.evaluate(); var same = linked(source('export var meta = () => import.meta', { meta(meta) { meta.mine = 1 } })); same.native.evaluate()");
    IS("text([plain.namespace.meta(), same.namespace.meta(), plain.namespace.meta() === plain.namespace.meta()])", "[{},{\"mine\":1},true]");
    IS("var throws = linked(source('import.meta', { meta() { throw 3 } })); failure(() => throws.native.evaluate()) + throws.status", "3errored");
    is_strict_by_flags = true;
    IS("var held = linked(source('globalThis.ran = 1', { context: c })); var refused = failure(() => held.native.evaluate(5)); refused.code + held.status", "ERR_INVALID_ARG_VALUElinked");
    is_strict_by_flags = false;
    IS("var slow = linked(source('for (;;) {}', { context: c })); failure(() => slow.native.evaluate(5)).code + slow.status", "ERR_SCRIPT_EXECUTION_TIMEOUTerrored");
    js("var dep = linked(source('export var url = import.meta.url', { meta() { throw 3 } })), before = linked(source('globalThis.ranBefore = true'))");
    js("var root = linked(source('import \"before\"; import { url } from \"dep\"; globalThis.ranRoot = true'), before, dep)");
    IS("text([failure(() => root.native.evaluate()), root.status, dep.status])", "[3,\"errored\",\"errored\"]");
    IS("text([failure(() => dep.native.evaluate()), failure(() => root.native.evaluate())])", "[3,3]");
    js("var other = linked(source('import \"before\"; import \"dep\"; globalThis.ranOther = true'), before, dep)");
    IS("text([failure(() => other.native.evaluate()), other.status])", "[3,\"errored\"]");
    IS("typeof ranRoot + typeof ranOther", "undefinedundefined");
    js("var asks = [], ask = name => ({ meta() { asks.push(name); if (name === 'leaf') throw 4 } })");
    js("var leaf = linked(source('import.meta', ask('leaf'))), aside = linked(source('import \"leaf\"; import.meta', ask('aside')), leaf), middle = linked(source('import \"leaf\"; import.meta', ask('middle')), leaf)");
    js("var top = linked(source('import \"middle\"; import \"aside\"; import.meta', ask('top')), middle, aside)");
    IS("text([failure(() => top.native.evaluate()), top.status, middle.status, leaf.status, aside.status, asks])", "[4,\"errored\",\"errored\",\"errored\",\"linked\",[\"leaf\"]]");
    IS("text([middle.error, failure(() => aside.native.evaluate()), aside.status])", "[4,4,\"errored\"]");
    js("var names = runInContext('Object.getOwnPropertyNames(globalThis)', createContext({ zz: 1, Array: 2 }))");
    CHECK(holds("names[0] === 'zz' && names[1] === 'Array' && names.indexOf('Array', 2) === -1 && names.includes('Math')"));
}

static void count_unhandled(JSContext *context, JSValueConst promise, JSValueConst reason, bool is_handled, void *opaque)
{
    *(int *)opaque += is_handled ? -1 : 1;
}

static void import_meta_is_made_before_the_body(void)
{
    js("var log = [], noted = name => ({ identifier: name, meta(meta, module) { log.push('meta of ' + name); meta.name = name; meta.module = module } })");
    js("var first = linked(source('log.push(\"dep \" + import.meta.name)', noted('dep'))), quiet = linked(source('log.push(\"quiet\")', noted('quiet')))");
    js("var root = linked(source('import \"dep\"; import \"quiet\"; log.push(\"top\"); export const f = () => import.meta; log.push(import.meta === f())', noted('top')), first, quiet)");
    js("log.push('linked'); root.native.evaluate()");
    IS("log.join()", "linked,meta of dep,dep dep,quiet,meta of top,top,true");
    js("log.length = 0; var late = linked(source('log.push(\"late\"); export const f = () => import.meta', noted('late'))); late.native.evaluate(); log.push('evaluated'); late.namespace.f()");
    IS("log.join() + (late.namespace.f().module === late)", "meta of late,late,evaluatedtrue");
    js("log.length = 0; var broken = linked(source('log.push(\"body\"); await 1; import.meta', { meta() { throw 5 } })), over = linked(source('import \"bad\"; log.push(\"over\")'), broken); log.push(failure(() => over.native.evaluate()))");
    IS("broken.status + over.status", "errorederrored");
    jobs();
    IS("log.join() + broken.status + over.status", "5errorederrored");
    js("log.length = 0; var slow = linked(source('log.push(\"slow\"); await 1; log.push(\"end\")')), after = linked(source('import \"slow\"; log.push(\"after\"); import.meta', { meta() { log.push('meta'); throw 5 } }), slow); log.push(failure(() => after.native.evaluate()))");
    IS("log.join() + after.status + slow.status", "slow,meta,5erroredevaluating");
    jobs();
    IS("log.join() + after.status + slow.status", "slow,meta,5,enderroredevaluated");
    js("log.length = 0; var stuck = linked(source('await 1; import.meta', { meta() { for (;;); } })); log.push(failure(() => stuck.native.evaluate(5))?.code)");
    jobs();
    IS("log.join() + stuck.status", "ERR_SCRIPT_EXECUTION_TIMEOUTerrored");
    js("log.length = 0; var early = linked(source('export const f = () => import.meta; export function g() { return import.meta } log.push(import.meta === seen)', noted('early'))), seen = early.namespace.g()");
    IS("log.length + text(seen) + (Object.getPrototypeOf(seen) === null)", "0{}true");
    js("early.native.evaluate()");
    IS("log.join() + seen.name", "meta of early,trueearly");
    js("log.length = 0; var refused = linked(source('export function f() { return import.meta } log.push(\"body\")', { meta(meta) { log.push('asked'); throw 6 } }))");
    js("log.push(typeof refused.namespace.f()); log.push(failure(() => refused.native.evaluate()))");
    IS("log.join() + refused.status", "object,asked,6errored");
    js("var gone; (() => { const own = linked(source('import.meta.x', { meta(meta, module) { meta.module = module } })); own.native.evaluate(); gone = new WeakRef(own) })()");
    jobs();
    collect();
    IS("gone.deref()", "undefined");
}

static void module_meta(void)
{
    js("var asked = 0, meta = value => { asked++; value.mine = 1 }");
    js("linked(source('const meta = 1; // import.meta', { meta })).native.evaluate()");
    IS("asked", "0");
    IS("var zero = linked(source('var a = \"\\0\"; export var f = () => () => import.meta.mine', { meta })); zero.native.evaluate(); zero.namespace.f()() + '' + asked", "11");
    CHECK(holds("var e = failure(() => source('\\nlet a = ;', { identifier: 'cut.mjs', lineOffset: 3 })); e.stack.includes('cut.mjs:5') && !e.stack.includes('\\x01')"));
    IS("runInThisContext('#!/bin/x\\n5', { columnOffset: 3 })", "5");
    int unhandled = 0;
    JS_SetHostPromiseRejectionTracker(rt, count_unhandled, &unhandled);
    js("var late = linked(source('for (;;) {}')); failure(() => late.native.evaluate(5))");
    CHECK(!unhandled);
    JS_SetHostPromiseRejectionTracker(rt, NULL, NULL);
}

static void synthetic_modules(void)
{
    js("var s = synthetic(['a', 'default'], function () { this.native.setExport('a', 5); this.ran = (this.ran ?? 0) + 1 })");
    IS("s.status", "linked");
    js("var user = linked(source('import d, { a } from \"s\"; export var got = [a, d]'), s)");
    IS("user.native.evaluate(); text([user.namespace.got[0], user.namespace.got[1] === undefined, s.ran, s.status])", "[5,true,1,\"evaluated\"]");
    IS("s.native.setExport('a', 6); s.native.getNamespace().a", "6");
    IS("var e = failure(() => s.native.setExport('b', 6)); e.name + e.message", "ReferenceErrorExport 'b' is not defined in module");
    IS("failure(() => s.native.link([], [])).message", "This function must be called on a SourceTextModule");
    IS("var t = synthetic([], () => { throw 9 }); failure(() => t.native.evaluate()) + t.status", "9errored");
    IS("var over = linked(source('import \"t\"'), t); failure(() => over.native.evaluate()) + over.status", "9errored");
}

static void import_phases(void)
{
    js("var phases = [], ends = [], here = linked(source('export const a = 1', { identifier: 'here' })); here.native.evaluate()");
    js("for (const form of ['', '.defer', '.source']) for (const give of [here, here.namespace, 5]) runInThisContext(`import${form}('x')`, { importModuleDynamically(name, owner, attributes, phase) { phases.push(phase); return give } }).then(v => ends.push(typeof v === 'object' ? v.a : v), e => ends.push(e.code))");
    jobs();
    IS("[...new Set(phases)].join()", "evaluation,defer,source");
    IS("ends.join()", "1,1,5,1,1,5,ERR_SOURCE_PHASE_NOT_DEFINED,ERR_VM_MODULE_NOT_MODULE,ERR_VM_MODULE_NOT_MODULE");
    js("var log = [], put = linked(source('log.push(\"dep\"); export const a = 1')), late = source('import defer * as ns from \"x\"; log.push(\"main\", ns[Symbol.toStringTag], ns.a); export { ns }')");
    IS("late.native.getModuleRequests()[0].phase", "defer");
    js("linked(late, put); late.native.evaluate()");
    IS("log.join() + put.status", "dep,main,Deferred Module,1evaluated");
    js("var kept = late.namespace.ns; put = late = undefined");
    jobs();
    collect();
    IS("kept.a", "1");
    js("var target = source('1', { identifier: 'target' }), wants = source('import source m from \"x\"'), refused = failure(() => linked(wants, target))");
    IS("refused.name + refused.code + refused.message + wants.status", "SyntaxErrorERR_SOURCE_PHASE_NOT_DEFINEDSource phase import object is not defined for module 'target'unlinked");
}

static void waiting_modules(void)
{
    js("var release; var gate = new Promise(resolve => release = resolve); var tla = linked(source('export var v = await gate')); var after = linked(source('import { v } from \"tla\"; export var w = v + 1'), tla); var done = []");
    IS("text([tla.native.hasTopLevelAwait(), after.native.hasTopLevelAwait(), after.native.hasAsyncGraph()])", "[true,false,true]");
    js("after.native.evaluate().then(() => done.push(after.status, after.namespace.w))");
    IS("tla.status + after.status", "evaluatingevaluating");
    js("tla = undefined");
    collect();
    js("release(4)");
    jobs();
    IS("text(done)", "[\"evaluated\",5]");
    js("var weak; (() => { var gone = linked(source('export var f = () => import.meta; export var r = await Promise.reject(1)')); weak = new WeakRef(gone); gone.native.evaluate().catch(e => done.push(e)) })()");
    collect();
    jobs();
    js("failure(() => { throw 2 })");
    collect();
    IS("text(done) + weak.deref()", "[\"evaluated\",5,1]undefined");
    js("var kept; (() => { var gone = linked(source('export var f = () => import.meta')); gone.native.evaluate(); weak = new WeakRef(gone); kept = gone.namespace.f })()");
    jobs();
    collect();
    IS("typeof kept() + typeof weak.deref()", "objectobject");
    js("kept = undefined");
    jobs();
    collect();
    IS("weak.deref()", "undefined");
}

static bool imports_from(const char *source, const char *file)
{
    imported_from[0] = 0;
    JSValue result = JS_Eval(ctx, source, strlen(source), "/made/here.js", JS_EVAL_TYPE_GLOBAL);
    CHECK(!JS_IsException(result));
    JS_FreeValue(ctx, result);
    jobs();
    bool is_same = !strcmp(imported_from, file);
    if (!is_same)
        printf("     from: %s\n", imported_from);
    return is_same;
}

/// Code made from text imports from the script that made it. A frame that only returns the value of another call does not count, a constructor that nobody wrote is code of the
/// host and has no file, and `<input>` may be the name of a script like any other.
static void code_from_text_imports_from_its_script(void)
{
    CHECK(imports_from("eval('import(\"t\")')", "/made/here.js") && imports_from("(0, eval)('import(\"t\")')", "/made/here.js") && imports_from("new Function('import(\"t\")')()", "/made/here.js"));
    CHECK(imports_from("eval('eval(\"import(1)\")')", "/made/here.js") && imports_from("['import(1)'].map(eval)", "/made/here.js") && imports_from("new (class extends Function { constructor(code) { super(code) } })('import(1)')()", "/made/here.js"));
    CHECK(imports_from("new (class extends Function {})('import(1)')()", "<input>") && imports_from("Promise.resolve('import(1)').then(eval)", "<input>"));
    js("var made = JSON.stringify('import(1)'), other = USE_MAIN_CONTEXT_DEFAULT_LOADER");
    CHECK(imports_from("runInThisContext('eval(' + made + ')', { filename: '/other/file.js', importModuleDynamically: other })", "/other/file.js"));
    CHECK(imports_from("runInThisContext('eval(' + made + ')', { filename: '<input>', importModuleDynamically: other })", "<input>"));
    CHECK(imports_from("runInThisContext('import(1)\\n//# sourceURL=/named/so.js', { filename: '/other/file.js', importModuleDynamically: other })", "/other/file.js"));
    CHECK(imports_from("runInThisContext('eval(' + made + ')\\n//# sourceURL=/named/so.js', { filename: '/other/file.js', importModuleDynamically: other })", "/other/file.js"));
    CHECK(imports_from("runInNewContext('eval(' + made + ')\\n//# sourceURL=/named/so.js', {}, { filename: '/other/file.js', importModuleDynamically: other })", "/other/file.js"));
    CHECK(imports_from("runInThisContext('(function strict() { \"use strict\"; return (0, eval)(' + made + ') })', { filename: '/other/file.js', importModuleDynamically: other })()", "/made/here.js"));
    CHECK(imports_from("runInThisContext('(function strict() { \"use strict\"; return (0, eval)(' + made + ') })', { filename: '/other/file.js' })()", "/made/here.js"));
    CHECK(imports_from("runInThisContext('(function strict() { \"use strict\"; return Function(' + made + ') })', { filename: '/other/file.js' })()()", "/made/here.js"));
    CHECK(imports_from("runInThisContext('(function strict() { \"use strict\"; const made = (0, eval)(' + made + '); return made })', { filename: '/other/file.js' })().catch(() => {})", ""));
    js("delete globalThis.made; delete globalThis.other");
}

static void module_imports_and_cache(void)
{
    js("var out = []; var target = linked(source('export var here = 1')); target.native.evaluate()");
    js("var m = linked(source('export var got = import(\"t\")', { importer: (specifier, owner) => { out.push(specifier, owner === m); return target } })); m.native.evaluate(); m.namespace.got.then(ns => out.push(ns === target.namespace))");
    js("var n = linked(source('export var got = import(\"t\")', { importer: () => ({ no: 'module' }) })); n.native.evaluate(); n.namespace.got.catch(e => out.push(e.code))");
    js("runInThisContext('import(\"t\")', { importModuleDynamically: async () => target }).then(ns => out.push(ns.here))");
    js("runInThisContext('import(\"t\")', { importModuleDynamically: () => bad }).catch(e => out.push(e.message))");
    js("runInThisContext('import(\"t\")', { importModuleDynamically: () => hole }).catch(e => out.push(e.code))");
    jobs();
    IS("text(out.sort())", "[1,\"ERR_VM_MODULE_NOT_MODULE\",\"ERR_VM_MODULE_STATUS\",\"boom\",\"t\",true,true]");
    js("var d = source('export var q = 1').native.createCachedData()");
    CHECK(holds("source('export var q = 1', { cachedData: d }).status === 'unlinked'"));
    IS("failure(() => source('export var q = 2', { cachedData: d })).code", "ERR_VM_MODULE_CACHED_DATA_REJECTED");
    js("var ofScript = new Script('1').createCachedData(), ofModule = source('1').native.createCachedData()");
    IS("failure(() => source('1', { cachedData: ofScript })).code", "ERR_VM_MODULE_CACHED_DATA_REJECTED");
    CHECK(holds("new Script('1', { cachedData: ofModule }).cachedDataRejected"));
    CHECK(holds("new Script('1', { cachedData: ofScript }).cachedDataRejected === false && source('1', { cachedData: ofModule }).status === 'unlinked'"));
    js("var c = createContext({ order: [] }, { microtaskMode: 'afterEvaluate' }); var own = linked(source('Promise.resolve().then(() => order.push(1)); order.push(0)', { context: c })); var p = own.native.evaluate()");
    IS("text(c.order) + (p instanceof Promise)", "[0,1]true");
}

static void module_imports_with_an_own_queue(void)
{
    js("var open = () => createContext({ out: [] }, { microtaskMode: 'afterEvaluate' })");
    js("var c = open(); var target = linked(source('export var here = 1')); target.native.evaluate(); var m = linked(source('out.push((await import(\"t\")).here)', { context: c, importer: () => target })); m.native.evaluate()");
    IS("text(c.out)", "[]");
    jobs();
    IS("text(c.out)", "[]");
    js("runInContext('', c)");
    IS("text(c.out)", "[1]");
    js("c = open(); c.target = target; m = linked(source('const p = import(\"t\"); Promise.resolve().then(() => settle(target)); out.push((await p).here)', { context: c, importer: () => new Promise(resolve => { c.settle = resolve }) })); m.native.evaluate()");
    jobs();
    IS("text(c.out)", "[]");
    js("runInContext('', c)");
    IS("text(c.out)", "[1]");
    js("c = createContext({}); runInContext('Error.stackTraceLimit = 0', c)");
    IS("var e = failure(() => source('a b', { context: c })); e.stack === 'SyntaxError: ' + e.message", "true");
}

/// A callback inside of a loop of the engine has no function object, only code. An error from it gets the place in front of its stack all the same.
static void errors_out_of_loops(void)
{
#ifdef LOKMA_JIT
    const uint32_t runs = t2_runs_before;
    t2_runs_before = 1000;
#endif
    js("globalThis.looping = (body, rounds) => { const c = createContext({ bad: -1, rounds });"
       "const error = failure(() => runInContext(`'use strict';\\nfunction each(list) {\\n  return ${body};\\n}\\nfor (let i = 0; i < rounds; i++) each([1, 2, 3]);\\nbad = 2;\\neach([1, 2, 3]);`, c, { filename: 'loop.js' }));"
       "globalThis.each = runInContext('each', c); return top(error, 5) }");
    static const char *const bodies[] = { "list.map(x => { if (x === bad) throw new Error(1); return x + 1 })", "list.reduce((sum, x) => { if (x === bad) throw new Error(1); return sum + x }, 0)", "list.map(x => x === bad ? undefined.a : x)" };
    for (int i = 0; i < countof(bodies); i++) {
        char code[512];
        snprintf(code, sizeof(code), "var few = looping('%s', 0), many = looping('%s', 2000); 0", bodies[i], bodies[i]);
        js(code);
        IS("few.split('|')[0]", "loop.js:3");
        IS("many === few ? 'the same' : many", "the same");
#ifdef LOKMA_JIT
        const JSFunctionBytecode *each = JS_GetFunctionBytecode(lk_decode(js("each")));
        CHECK(each && each->second && t2_has_loop(each->second));
#endif
    }
#ifdef LOKMA_JIT
    t2_runs_before = runs;
#endif
    js("delete globalThis.looping; delete globalThis.each; few = many = undefined");
}

static void garbage(void)
{
    Bun__NodeVM__setNewContextsHaveGC(true);
    IS("runInContext('typeof gc', createContext({}))", "function");
    Bun__NodeVM__setNewContextsHaveGC(false);
    IS("runInContext('typeof gc', createContext({}))", "undefined");
    for (int i = 0; i < LK_PRIVATE_COUNT; i++)
        if (private_symbols[i] != LK_EMPTY)
            JS_FreeValue(ctx, lk_decode(private_symbols[i]));
    JS_FreeValue(ctx, buffer_prototype);
}

/// A promise whose `then` comes from an object that a script has made is no ordinary one, also as long as nobody has read that `then` and it is not made.
static void a_then_that_waits_is_not_the_one_of_the_engine(void)
{
    js("globalThis.Asked = class { constructor() { this.then = this.then.bind(this) } then() {} }; for (let i = 0; i < 60; i++) new Asked(); globalThis.asked = new Asked(); undefined");
    CHECK(waits_if_translated("asked", "then"));
    CHECK(!node_vm_is_ordinary_promise(ctx, lk_decode(js("Object.setPrototypeOf(Promise.resolve(1), asked)"))));
    CHECK(!node_vm_is_ordinary_promise(ctx, lk_decode(js("Object.setPrototypeOf(Promise.resolve(1), Object.create(asked))"))));
    CHECK(node_vm_is_ordinary_promise(ctx, lk_decode(js("Promise.resolve(1)"))));
    CHECK(waits_if_translated("asked", "then"));
    js("delete globalThis.Asked; delete globalThis.asked");
}

static int reading_questions, reading_stop;

static int is_the_reading_stop(JSContext *c, void *opaque)
{
    c->interrupt_counter = 1;
    return ++reading_questions == reading_stop;
}

/// `node:vm` has its own ways into the parser. A stop at any token must leave no code behind: what the parser has misread would run.
static void a_stop_while_reading_leaves_no_code(void)
{
    static const char script[] = "globalThis.k = (2) - 1; [(1), (a = 1) => a].length - 5";
    static const char module[] = "export const { a } = { a: (1) - 5 }; export default (a) - 5";
    JSInterruptHandler *handler = rt->interrupt_handler;
    void *opaque = rt->interrupt_opaque;
    int stops[2] = { 0, 0 };
    bool was_asked = true;
    for (int kind = 0; kind < 2; kind++, was_asked = true) {
        for (reading_stop = 1; was_asked && reading_stop < 1000; reading_stop++) {
            LkStringView url;
            JSAtom name = JS_NewAtom(ctx, "stopped.js");
            reading_questions = 0;
            ctx->interrupt_counter = 1;
            JS_SetInterruptHandler(rt, is_the_reading_stop, NULL);
            JSValue code = JS_EXCEPTION;
            JSModuleDef *made = NULL;
            if (kind)
                made = node_vm_parse_module(ctx, module, strlen(module), name, 1);
            else
                code = node_vm_parse(ctx, script, strlen(script), "stopped.js", 1, JS_EVAL_TYPE_GLOBAL, -1, NULL, &url);
            JS_SetInterruptHandler(rt, NULL, NULL);
            was_asked = reading_questions >= reading_stop;
            stops[kind] += was_asked;
            JSValue error = JS_GetException(ctx);
            CHECK((made || !JS_IsException(code)) == !was_asked && JS_IsUncatchableError(error) == was_asked);
            JS_FreeValue(ctx, error);
            JS_FreeValue(ctx, code);
            if (made)
                js_free_module_def(ctx, made);
            JS_FreeAtom(ctx, name);
        }
    }
    CHECK(stops[0] > 20 && stops[1] > 20);
    JS_SetInterruptHandler(rt, handler, opaque);
}

RUN_TESTS({ "setup", setup }, { "eval is named without node:vm", eval_is_named_without_node_vm }, { "compiled text is told from files", compiled_text_is_told_from_files }, { "names", names },
    { "scripts are counted while blocks are", scripts_are_counted_while_blocks_are }, { "inherited", inherited }, { "proxies", proxies }, { "descriptors", descriptors }, { "whole globals", whole_globals }, { "realms", realms },
    { "shadow realms of contexts", shadow_realms_of_contexts },
    { "errors of scripts", errors_of_scripts }, { "option errors", option_errors }, { "strings", strings }, { "spy targets", spy_targets }, { "time limits", time_limits }, { "a run takes no stop that is not its own", a_run_takes_no_stop_that_is_not_its_own }, { "own queue", own_queue },
    { "imports with an own queue", imports_with_an_own_queue }, { "a then that waits is not the one of the engine", a_then_that_waits_is_not_the_one_of_the_engine },
    { "errors without frames", errors_without_frames },
    { "errors out of loops", errors_out_of_loops },
    { "functions", functions }, { "cached data", cached_data }, { "imports", imports }, { "modules", modules }, { "module cycles", module_cycles },
    { "module contexts", module_contexts }, { "module meta", module_meta }, { "import.meta is made before the body", import_meta_is_made_before_the_body }, { "synthetic modules", synthetic_modules }, { "import phases", import_phases }, { "waiting modules", waiting_modules }, { "module imports and cache", module_imports_and_cache }, { "code from text imports from its script", code_from_text_imports_from_its_script }, { "module imports with an own queue", module_imports_with_an_own_queue },
    { "a stop while reading leaves no code", a_stop_while_reading_leaves_no_code }, { "a host finishes its work behind a stop", a_host_finishes_its_work_behind_a_stop },
    { "garbage", garbage })
