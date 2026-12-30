#include "harness.h"
#ifndef _WIN32
#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>
#endif

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static void prepare(void)
{
    setenv("TZ", "CET-1CEST,M3.5.0,M10.5.0/3", 1);
    tzset();
    js("globalThis.compiles = (pattern, flags) => {"
       "  try { new RegExp(pattern, flags); return true } catch (error) { if (error.name !== 'SyntaxError') throw error; return false }"
       "};"
       "globalThis.show = date => [date.getMonth() + 1, date.getDate(), date.getHours(), date.getMinutes(), date.getTime() / 60000].join();"
       "undefined");
}

static void rules_of_a_class_end_with_the_class(void)
{
    CHECK(holds("/a-b/v.exec('xa-b').index === 1 && new RegExp('a-b', 'vi').test('A-B')"));
    CHECK(holds("['a&&b', 'a/b', '::', 'a--b', '-', '~~', '(?<=-)b'].every(text => compiles(text, 'v'))"));
    CHECK(holds("new RegExp('a&&b', 'v').test('a&&b') && new RegExp('(?<=-)b', 'v').test('-b')"));
    CHECK(holds("['[a-]', '[-a]', '[^-]', '[(]', '[&&]', '[a|b]', 'a]b', 'a}b', 'a{b', 'a\\\\-b'].every(text => !compiles(text, 'v'))"));
    CHECK(holds("/[\\-]/v.test('-') && !/[a--b]/v.test('b') && !/[a&&b]/v.test('a')"));
}

static void groups_that_take_part_together_have_different_names(void)
{
    CHECK(holds("['(?<a>x)(?<a>y)', '(?<a>x)(?:b|c)(?<a>y)', '(?:(?<a>x)|b)(?<a>z)', '(?:(?<a>x)|(?<a>y))(?<a>z)', '(?<a>x(?<a>y))',"
                " '(?<a>x(?:q|(?<a>y)))', '(?<a>(?:q|w)|(?<a>y))', '(?=(?<a>x)|c)(?<a>z)', '(?<!(?<a>x)|c)(?<a>z)', '(x)|(?<a>y)(z|w)(?<a>k)',"
                " '(?:(?<a>x)|(?<b>y))(?:(?<b>z)|c)'].every(text => !compiles(text, '') && !compiles(text, 'v'))"));
    CHECK(holds("['(?<a>x)|(?<a>y)', '(?:(?<a>x)|(?<a>y))|(?<a>z)', '(?:b|c)(?<a>x)|(?:d|(?<a>y))',"
                " '(?:(?<a>x)|(?<b>y)|(?<a>k)(?:1|2))|(?:(?<b>z)|(?<a>c))'].every(text => compiles(text, '') && compiles(text, 'v'))"));
    CHECK(holds("const twice = /(?:(?<a>x)|(?<a>y))\\k<a>(q)(?<b>r)/.exec('yyqr'); twice.groups.a === 'y' && twice.groups.b === 'r' && twice[3] === 'q'"));
    CHECK(holds("'zyx'.replace(/(?<a>x)|(?<a>y)/g, '[$<a>]') === 'z[y][x]'"));
    CHECK(holds("new RegExp('(?<a>x)' + '|b'.repeat(300) + '|(?<a>y)').exec('y').groups.a === 'y'"));
}

static void local_time_is_right_around_a_change(void)
{
    CHECK(holds("show(new Date(2024, 2, 31, 1, 30)) === '3,31,1,30,28530750'"));
    CHECK(holds("show(new Date(2024, 2, 31, 2, 30)) === '3,31,3,30,28530810'"));
    CHECK(holds("show(new Date(2024, 2, 31, 3, 30)) === '3,31,3,30,28530810'"));
    CHECK(holds("show(new Date(2024, 9, 27, 2, 30)) === '10,27,2,30,28833150'"));
    CHECK(holds("show(new Date(2024, 9, 27, 3, 0)) === '10,27,3,0,28833240'"));
    CHECK(holds("var date = new Date(2024, 2, 31, 12); date.setHours(0); show(date) === '3,31,0,0,28530660'"));
    CHECK(holds("date.setHours(3); show(date) === '3,31,3,0,28530780'"));
    CHECK(holds("date = new Date(2024, 9, 27, 12); date.setHours(1); show(date) === '10,27,1,0,28833060'"));
    CHECK(holds("date = new Date(Date.UTC(2024, 9, 27, 1, 30)); date.setMinutes(31); show(date) === '10,27,2,31,28833151'"));
    CHECK(holds("Date.parse('2024-03-31T03:30:00') === 28530810 * 60000 && Date.parse('2024-10-27T02:30:00') === 28833150 * 60000"));
    CHECK(holds("Number.isNaN(new Date(1e9, 0).getTime()) && Number.isNaN(new Date(275760, 8, 14).getTime())"));
    js("delete globalThis.date");
}

static void nan_is_an_index_of_a_typed_array(void)
{
    js("globalThis.parent = Object.getPrototypeOf(Uint8Array.prototype); parent.NaN = 'inherited'; parent.NaNa = 'inherited'; globalThis.bytes = new Uint8Array(1)");
    CHECK(holds("bytes.NaN === undefined && !('NaN' in bytes) && bytes[NaN] === undefined && bytes.NaNa === 'inherited'"));
    CHECK(holds("bytes.NaN = 1; Reflect.set(bytes, 'NaN', 1) && Object.keys(bytes).join() === '0' && delete bytes.NaN"));
    CHECK(holds("!Reflect.defineProperty(bytes, 'NaN', { value: 1 }) && !Object.hasOwn(bytes, 'NaN')"));
    CHECK(holds("bytes['-NaN'] = 1; Object.keys(bytes).join() === '0,-NaN'"));
    CHECK(holds("bytes['-\\u0416\\u0416'] === undefined && bytes['-N\\u0416'] === undefined && !('-\\u0416\\u0416' in bytes)"));
    CHECK(holds("({ NaN: 2 })[NaN] === 2 && parent.NaN === 'inherited'"));
    CHECK(holds("['NaN', 'Infinity'].every(name => {"
                "  const scope = () => Object.defineProperty(Object.create(bytes), name, { value: 1, configurable: true });"
                "  const assign = strict => new Function('scope', `with (scope) { (function () { ${strict}; ${name} = (delete scope.${name}, 0) })() }`);"
                "  try { assign('\"use strict\"')(scope()); return false } catch (error) { if (error.name !== 'ReferenceError') throw error }"
                "  const sloppy = scope();"
                "  const bound = Object.hasOwn(sloppy, name);"
                "  assign('')(sloppy);"
                "  return bound && !Object.hasOwn(sloppy, name);"
                "})"));
    js("delete parent.NaN; delete parent.NaNa; delete globalThis.parent; delete globalThis.bytes");
}

static JSModuleDef *load_module(JSContext *context, const char *name, void *opaque)
{
    const char *text = "export let x = 1; export * as again from 'b'; export let y = 2";
    JSValue module = JS_Eval(context, text, strlen(text), name, JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
    JSModuleDef *definition = JS_IsException(module) ? NULL : JS_VALUE_GET_PTR(module);
    JS_FreeValue(context, module);
    return definition;
}

static JSValue compile_module(const char *text)
{
    return JS_Eval(ctx, text, strlen(text), "a", JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
}

static void a_module_is_linked_again(void)
{
    JS_SetModuleLoaderFunc(rt, NULL, load_module, NULL);
    JSValue module = compile_module("import { x, again, y } from 'b'; export let own = 1; export { x as same }; import { missing } from 'b'");
    CHECK(!JS_IsException(module));
    CHECK(js_create_module_function(ctx, JS_VALUE_GET_PTR(module)) == 0);
    for (int i = 0; i < 3; i++) {
        CHECK(js_link_module(ctx, JS_VALUE_GET_PTR(module)) < 0);
        CHECK(threw("SyntaxError"));
    }
    JS_FreeValue(ctx, module);
    JS_SetModuleLoaderFunc(rt, NULL, NULL, NULL);
}

static void a_var_does_not_hide_a_binding_of_the_module(void)
{
    static const struct { const char *text; bool is_refused; } modules[] = {
        { "let a = null; { var a }", true },
        { "const a = null; { { var a } }", true },
        { "using a = null; { var a }", true },
        { "class a {} { var a }", true },
        { "function a() {} { var a }", true },
        { "let a = null; for (var a of []);", true },
        { "let a = null; for (var a = 1; false;);", true },
        { "let a = null; try {} catch { var a }", true },
        { "{ var a } let a", true },
        { "let a = null; function f() { var a }", false },
        { "let a = null; { function a() {} }", false },
        { "var a = null; { var a }", false },
        { "var a = null; { let a }", false },
    };
    for (size_t i = 0; i < countof(modules); i++) {
        JSValue module = compile_module(modules[i].text);
        CHECK(JS_IsException(module) == modules[i].is_refused);
        if (JS_IsException(module))
            CHECK(threw("SyntaxError"));
        JS_FreeValue(ctx, module);
    }
}

static void powers_have_the_digits_of_bun(void)
{
    CHECK(holds("[10 ** 23, 10 ** 200, 1.1 ** 999, 1.1 ** 1001, 7.3 ** 0.5, 7.3 ** -0.5, 10 ** -5].join() === "
        "'1e+23,1.0000000000000005e+200,2.24539356182363e+41,2.7169262098066285e+41,2.701851217221259,0.3701166050988026,0.00001'"));
    CHECK(holds("Object.is((-0) ** 3, -0) && (-0) ** 0.5 === 0 && Object.is((-0) ** 0.5, 0) && (-Infinity) ** 0.5 === Infinity"));
    CHECK(holds("Number.isNaN(1 ** Infinity) && NaN ** 0 === 1 && 2 ** -1 === 0.5 && Math.pow(0, 0) === 1"));
}

static void errors_have_the_positions_of_bun(void)
{
    static const struct { const char *program, *columns; } places[] = {
        { "for (const x of 5);", "14" },
        { "[...{}]", "5" },
        { "Math.max(...5)", "13" },
        { "let s=Symbol('q'); s+1", "20" },
        { "let s=Symbol(); +s", "17" },
        { "1n+1", "1" },
        { "'use strict'; delete Object.freeze({a:1}).a", "43" },
        { "class E extends 5{}", "17" },
        { "let [a]=null", "5" },
        { "let {a}=undefined", "18" },
        { "for (const {a} of 5) {}", "16" },
        { "for (const [a] of [1]) {}", "12" },
        { "for (const {a} of [null]) {}", "16" },
        { "function* g() { yield* 5 } [...g()]", "24 32" },
        { "const { x: [a] } = {}", "12" },
        { "let { a = q } = {}", "12" },
        { "'use strict'; let o = { b: Object.freeze({ a: 1 }) }; delete o.b.a", "66" },
        { "let s = Symbol(); 'a' + s", "19" },
        { "let s = Symbol(); 'a' + s + 'b'", "26" },
        { "let s = Symbol(); s < 1", "19" },
        { "let o = { set x(v) { null.x } }; [o.x] = [1]", "26 34" },
        { "let o = { set x(v) { null.x } }; ({ a: o.x } = { a: 1 })", "26 42" },
        { "class A { constructor() { null.x } } new A", "31 38" },
        { "class A { constructor() { } } A()", "22 32" },
        { "let q = 1; q.x; class A { static { null.y } }", "40 17" },
        { "Math.max(1, ...5)", "16" },
        { "with (null) { }", "11" },
        { "let o = { p: { valueOf() { null.x } } }; o.p++", "32 43" },
        { "let x = 1; x && 1n + 1", "12" },
        { "let x = 0; Math.abs(1 + 1n + 1)", "21" },
        { "let x = 0; 2 + -x + 1n", "12" },
        { "let x = {}; x instanceof x.b + 1", "26" },
        { "let x = { valueOf() { null.x } }; x == 1", "27 36" },
        { "let x = { toString() { null.x } }; x + 'b' + 1", "28 37" },
        { "let o = {}; delete o.a[o]", "25" },
        { "'use strict'; const f = Object.freeze; delete f({ a: 1 }).a; ", "59" },
        { "let o = { [Symbol.iterator]() { return { next() { return 1 } } } }; for (let x of o) { Math.abs(1) }", "80" },
        { "let o = { [Symbol.iterator]() { return { next() { return {} }, return() { null.x } } } }; for (let x of o) { break }", "79 102" },
        { "let o = { [Symbol.iterator]() { return { next() { null.x } } } }; let [a] = o", "55 71" },
        { "let o = {}; let { a: { b } } = o", "33" },
        { "let o = {}; let { b } = o.a", "26" },
        { "let o = {}; let { b, ...c } = o.a", "32" },
        { "let o = {}; ({ ...o.a.b } = {})", "14" },
        { "const o = { m({ a: { b } }) { } }; o.m({})", "13 39" },
        { "for (const [k, { v }] of [[1]]) { }", "12" },
        { "for (const { k: [v] } of [{}]) { }", "17" },
        { "let x = {}; class E extends x.y { }", "29" },
        { "let x = {}; new Map(1, ...x.y)", "27" },
        { "function* g(o) { yield* o.a } g({}).next()", "25 41" },
        { "let o = {}; with (o.a) { }", "22" },
        { "let o = { toString() { null.x } }; ({ a: 1, [o]: 1 })", "28 47" },
        { "let o = { toString() { null.x } }; class A { [o]() { } }", "28 48" },
        { "const f = ({ a }) => { return a }; f()", "32 37" },
        { "const f = ({ a }) => a.b.c; f()", "23 30" },
        { "const f = function ({ a }) { return a }; f()", "38 43" },
        { "const f = (x, { a }) => { if (x) { return a } }; f()", "32 51" },
        { "let a, c = { d: 1 }; a.b = Math.abs(c.d)", "23" },
        { "const a = 1, c = { d: 1 }; a = c.d", "29" },
        { "'use strict'; const o = Object.freeze({ a: 1 }); o.a++", "52" },
        { "'use strict'; const o = Object.freeze({ a: 1 }); ++o.a", "52" },
        { "let o = { b: { set a(v) { null.x } } }, c = { d: 1 }; o.b.a = 1 + c.d", "31 58" },
        { "let o = {}, k = { toString() { null.x } }, c = { d: 1 }; o[k] = c.d", "36 59" },
        { "let c = { d: 1 }; class A { #p; t(o) { o.#p = c.d } } new A().t({})", "41 64" },
        { "let { a } = null; Math.abs(1)", "23" },
        { "class A { constructor() { Math.abs(1) } } A()", "22 44" },
        { "let o = { [Symbol.iterator]() { return { next() { return {} }, return() { null.x } } } }; (function () { for (let x of o) { return Math.abs(1) } })()", "79 117 148" },
        { "let o = { [Symbol.iterator]() { return { next() { return {} }, return() { null.x } } } }; a: for (; ;) for (let x of o) { Math.abs(1); continue a }", "79 115" },
        { "let o = {}, k = { toString() { null.x } }; for (o[k] of [1]) { }", "36 50" },
        { "let { a: { c } = {}, b: { d } } = { b: undefined }", "49" },
        { "let o = { set x(v) { null.x } }; ({ a: o.x, b: o.y } = { a: 1 })", "26 42" },
        { "'use strict'; ({\\n  a: 1n +\\n    1 })", "2:6" },
        { "new\\n  Map(5)", "2:6" },
        { "let n = 0, o = { [Symbol.iterator]() { return { next() { if (n++) null.x; return {} } } } }, p = { q: 0 }; (function () { for (const x of o) for (let i = 0; i < 1; i++, p.q++) { if (i) return } })()", "71 136 197" },
        { "'use strict'; const o = Object.freeze({ a: 0 }); o.a ||= 3", "54" },
        { "'use strict'; const o = Object.freeze({ a: 1 }), c = { d: 1 }; o.a &&= c.d", "68" },
        { "let { a } =\\n  null; function f({ a }) {\\n  return a } f()", "3:15" },
        { "{\\n  using d = { [Symbol.dispose]() { null.x } };\\n}", "2:40 3:1" },
    };
    js("globalThis.columns = program => { try { (0, eval)(program) } catch (error) {"
       "  return error.stack.split('\\n').map(line => /<input>:([1-9]\\d*:\\d+)/.exec(line)?.[1].replace(/^1:/, '')).filter(Boolean).join(' ') } }; undefined");
    for (size_t i = 0; i < countof(places); i++) {
        char check[1024];
        snprintf(check, sizeof(check), "columns(\"%s\") === '%s'", places[i].program, places[i].columns);
        CHECK(holds(check));
    }
    CHECK(holds("(() => { try { (0, eval)('{\\n  using d = { [Symbol.dispose]() { globalThis.disposed = new Error().stack } };\\n  null.x\\n}') } catch {}"
                "  return /<input>:(\\d+:\\d+)\\)?\\n.*<input>:4:1/.test(disposed) })()"));
    js("delete globalThis.disposed");
    js("delete globalThis.columns");
}

static void a_token_can_be_the_target(void)
{
    js("globalThis.died = 0;"
       "(() => { const registry = globalThis.tokens = new FinalizationRegistry(() => died++); for (let i = 0; i < 3; i++) { const o = {}; registry.register(o, i, o) } })()");
    collect();
    jobs();
    CHECK(holds("died === 3"));
    js("delete globalThis.died; delete globalThis.tokens");
}

static void a_computed_key_is_converted_before_its_value(void)
{
    CHECK(holds("var order = []; ({ [{ toString() { order.push('key'); return 'k' } }]: order.push('value') }).k === 2 && order.join() === 'key,value'"));
    CHECK(holds("({ [1]: 'a', ['b' + 1]: 'b', [Symbol.iterator]: 'c' })[Symbol.iterator] === 'c' && ({ ['f']: () => 1 }).f.name === 'f'"));
}

static int completion_of(const char *text)
{
    JSValue module = JS_Eval(ctx, text, strlen(text), "print", JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPLETION | JS_EVAL_FLAG_COMPILE_ONLY);
    if (JS_IsException(module))
        return -2;
    JSModuleDef *definition = JS_VALUE_GET_PTR(module);
    JS_FreeValue(ctx, JS_EvalFunction(ctx, module));
    jobs();
    int number = -3;
    if (!JS_IsUndefined(definition->completion) && JS_ToInt32(ctx, &number, definition->completion))
        number = -4;
    return number;
}

static void a_default_export_is_the_completion_value(void)
{
    CHECK(completion_of("export default 7") == 7);
    CHECK(completion_of("5; export default 7") == 5);
    CHECK(completion_of("export default 7; 5") == 5);
    CHECK(completion_of("5; export default \"s\"") == 5);
    CHECK(completion_of("1; export default (2, 3)") == 3);
    CHECK(completion_of("5; export default -1") == -1);
    CHECK(completion_of("5; export default function () {}") == 5);
    CHECK(completion_of("export default 7; var x = 2") == 7);
}

static void promise_has_the_members_of_bun(void)
{
    CHECK(holds("Reflect.ownKeys(Promise).filter(key => typeof key === 'string').join() === "
        "'length,name,resolve,reject,race,all,allSettled,any,withResolvers,prototype,try'"));
    js("var seen = [], given = [];"
       "function Made(run) { run(value => { seen.push(JSON.stringify(value)) }, () => {}) }"
       "Made.resolve = () => ({ then(a, b) { given.push([a, b]) } });"
       "Promise.allSettled.call(Made, [1, 2]); given[0][0](1); given[0][1](2); given[0][0](3)");
    CHECK(holds("seen.length === 0"));
    CHECK(holds("given[1][1](9) === undefined && seen.join() === "
        "'[{\"status\":\"fulfilled\",\"value\":1},{\"status\":\"rejected\",\"reason\":9}]'"));
}

static void prototypes_have_the_member_order_of_bun(void)
{
    js("globalThis.names = object => Reflect.ownKeys(object).filter(key => typeof key === 'string' && key !== 'constructor').join()");
    CHECK(holds("names(BigInt.prototype) === 'toString,toLocaleString,valueOf' && names(Symbol.prototype) === 'description,toString,valueOf'"));
    CHECK(holds("names(Iterator.prototype) === 'toArray,forEach,some,every,find,reduce,map,filter,take,drop,flatMap,chunks,windows,includes,join'"));
    CHECK(holds("(12n).toLocaleString(16) === '12' && BigInt.prototype.toLocaleString.length === 0"));
    CHECK(holds("names(Number.prototype) === 'toLocaleString,valueOf,toFixed,toExponential,toPrecision,toString'"));
    CHECK(holds("Reflect.ownKeys(Number).join() === 'length,name,isFinite,isNaN,isSafeInteger,prototype,EPSILON,MAX_VALUE,MIN_VALUE,MAX_SAFE_INTEGER,"
                "MIN_SAFE_INTEGER,NEGATIVE_INFINITY,POSITIVE_INFINITY,NaN,parseInt,parseFloat,isInteger'"));
    CHECK(holds("Number.parseInt === parseInt && Number.parseFloat === parseFloat && Number.prototype.constructor === Number"));
    js("globalThis.TypedArray = Object.getPrototypeOf(Uint8Array)");
    CHECK(holds("names(TypedArray) === 'length,name,prototype,of,from'"));
    CHECK(holds("names(TypedArray.prototype) === 'toString,buffer,byteLength,byteOffset,copyWithin,sort,every,filter,entries,includes,fill,find,findLast,"
                "findIndex,findLastIndex,forEach,indexOf,join,keys,lastIndexOf,length,map,reduce,reduceRight,reverse,set,slice,some,subarray,toLocaleString,"
                "toReversed,toSorted,with,at,values' && TypedArray.prototype.toString === Array.prototype.toString"));
    CHECK(holds("[Int8Array, Int16Array, Float32Array, BigUint64Array].every(T => names(T) === 'length,name,prototype,BYTES_PER_ELEMENT'"
                "  && Object.getPrototypeOf(new T(1)) === T.prototype && !Object.getOwnPropertyDescriptor(T, 'prototype').configurable"
                "  && new T(1).byteLength === T.BYTES_PER_ELEMENT)"));
    CHECK(holds("Reflect.ownKeys(Uint8Array.prototype).join() === 'BYTES_PER_ELEMENT,constructor' || Reflect.ownKeys(Uint8Array.prototype).join() === "
                "'BYTES_PER_ELEMENT,setFromBase64,setFromHex,toBase64,toHex,constructor'"));
    js("delete globalThis.TypedArray");
    js("delete globalThis.names");
}

static JSModuleDef *load_cycle(JSContext *context, const char *name, void *opaque)
{
    const char *text = strcmp(name, "index") == 0 ? "import { f } from 'jsx'; import { F, F as G } from 'render'; export { F, G as H }; export const g = f"
        : strcmp(name, "jsx") == 0 ? "import { F, H } from 'index'; export function f() { return F + H }"
        : "export const F = 1";
    JSValue module = JS_Eval(context, text, strlen(text), name, JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
    JSModuleDef *definition = JS_IsException(module) ? NULL : JS_VALUE_GET_PTR(module);
    JS_FreeValue(context, module);
    return definition;
}

static void an_import_that_is_exported_is_found_in_a_cycle(void)
{
    static const char text[] = "import { g } from 'index'; globalThis.seen = g()";
    JS_SetModuleLoaderFunc(rt, NULL, load_cycle, NULL);
    JSValue result = JS_Eval(ctx, text, strlen(text), "cycle", JS_EVAL_TYPE_MODULE);
    CHECK(!JS_IsException(result));
    JS_FreeValue(ctx, result);
    CHECK(holds("seen === 2"));
    js("delete globalThis.seen");
    JS_SetModuleLoaderFunc(rt, NULL, NULL, NULL);
}

static void a_look_ahead_leaves_no_error_behind(void)
{
    CHECK(holds("[`a` / 2].length === 1 && [`${1}` / 2, {}.in / 2, { of: 4 }?.of / 2].length === 3"));
    CHECK(holds("(() => { const of = 4, o = { default: 6 }; return [of / 2, o.default / 2, `x${/y/.source}` / 1].join() })() === '2,3,NaN'"));
    CHECK(holds("typeof ((a = `x` / 2) => a) === 'function' && ((a = `6` / 2) => a)() === 3"));
    CHECK(holds("eval('var p, q; [p = `8` / 2, q] = [undefined, {}.of / 1]; p') === 4"));
    CHECK(holds("((a = (x => x)?.(/[)]/)) => a)().source === '[)]' && ((a = { b: 7 }?.[/[)]/.test(')') ? 'b' : 'c']) => a)() === 7"));
    CHECK(holds("[function (x) { if (x) {} /[`${x}]/.test(x); return 3 }][0]('') === 3"));
    CHECK(!JS_HasException(ctx));
}

static void an_instance_has_a_field_named_prototype(void)
{
    CHECK(holds("new class { prototype = 1 }().prototype === 1 && new class { 'prototype' = 2 }().prototype === 2"));
    CHECK(holds("['static prototype', 'constructor', 'static constructor', `'constructor'`].every(field => { try { eval(`(class { ${field} })`); return false } catch (error) { return error instanceof SyntaxError } })"));
}

static void syntax_errors_speak_as_in_bun(void)
{
    static const char *const programs[][2] = {
        { "const =", "Unexpected token '='. Expected a parameter pattern or a ')' in parameter list." },
        { "var 1", "Unexpected number '1'. Expected a parameter pattern or a ')' in parameter list." },
        { "var if = 1", "Cannot use the keyword 'if' as a variable name." },
        { "const if = 1", "Cannot use the keyword 'if' as a lexical variable name." },
        { "let a b", "Unexpected identifier 'b'. Expected ';' after variable declaration." },
        { "class A { x y }", "Unexpected identifier 'y'. Expected a ';' following a class field." },
        { "'a' 'b'", "Unexpected string literal 'b'" },
        { "x = if", "Unexpected keyword 'if'" },
        { "x = (", "Unexpected end of script" },
        { "let a; let a", "Cannot declare a let variable twice: 'a'." },
        { "class K {}; class K {}", "Cannot declare a class twice: 'K'." },
        { "(function () { let a; { var a } })", "Cannot declare a var variable that shadows a let/const/class variable: 'a'." },
        { "(function (a) { const a = 1 })", "Cannot declare a const variable twice: 'a'." },
        { "let q; function q() {}", "Cannot declare a function that shadows a let/const/class/function variable 'q'." },
        { "(0, eval)('let q; function q() {}')", "Cannot declare a function that shadows a let/const/class/function variable 'q'." },
        { "eval('const q = 1; function q() {}')", "Cannot declare a function that shadows a let/const/class/function variable 'q'." },
        { "(function () { 'use strict'; eval('class q {} function q() {}') })()", "Cannot declare a function that shadows a let/const/class/function variable 'q'." },
        { "(0, eval)('function q() {} let q')", "Cannot declare a let variable twice: 'q'." },
        { "(function () { let q; function q() {} })", "Cannot declare a function that shadows a let/const/class/function variable 'q'." },
        { "import.defers('a')", "Unexpected identifier 'defers'. \"import.\" can only be followed with meta, defer or source." },
    };
    for (size_t i = 0; i < countof(programs); i++) {
        JSValue result = JS_Eval(ctx, programs[i][0], strlen(programs[i][0]), "syntax.js", JS_EVAL_TYPE_GLOBAL);
        CHECK(JS_IsException(result));
        JSValue error = JS_GetException(ctx);
        JSValue message = JS_GetPropertyStr(ctx, error, "message");
        const char *text = JS_ToCString(ctx, message);
        CHECK(text && strcmp(text, programs[i][1]) == 0);
        JS_FreeCString(ctx, text);
        JS_FreeValue(ctx, message);
        JS_FreeValue(ctx, error);
    }
    CHECK(holds("(0, eval)('var a; function a() {} function a() {} var a; 1') === 1"));
    CHECK(holds("[0, eval].every(run => (run || (text => eval(text)))('let q; { function q() {} } if (1) { function q() {} } { let r } function r() {} function r() {} 1') === 1)"));
    CHECK(holds("String(Math.max) === 'function max() { [native code] }'"));
    CHECK(holds("String(function f() {}.bind()) === 'function f() { [native code] }'"));
    CHECK(holds("String(new Proxy(function x() {}, {})) === 'function ProxyObject() { [native code] }'"));
}

static void a_call_takes_many_arguments(void)
{
    js("globalThis.many = Array.from({ length: 200000 }, (v, i) => i); 0");
    CHECK(holds("Math.max(...many) === 199999 && ((...rest) => rest.length)(...many) === 200000"));
    CHECK(holds("(function (a, b) { return arguments.length + b }).apply(null, many) === 200001"));
    CHECK(holds("new (class { constructor(...all) { this.n = all.length } })(...many).n === 200000 && [].push(...many) === 200000"));
    CHECK(holds("[...(function* (...all) { yield all.at(-1) })(...many)][0] === 199999"));
    js("Math.max(...Array(700000))");
    CHECK(threw("RangeError"));
    js("(() => 7).bind(null, ...many)(...many)");
    CHECK(threw("RangeError"));
    JS_SetMaxStackSize(rt, 6 * 1024 * 1024);
    CHECK(holds("((...all) => [all.length, all[0], all[99999], all[100000], all[199999]].join())"
                ".bind(null, ...many.slice(0, 100000))(...many.slice(100000)) === '200000,0,99999,100000,199999'"));
    JS_SetMaxStackSize(rt, JS_DEFAULT_STACK_SIZE);
    js("delete globalThis.many");
}

static void a_text_that_nests_too_deep_is_a_range_error(void)
{
    js("var nested = '()=>'.repeat(20000) + '1', wide = 'Math.max(' + '1,'.repeat(65533) + '1)'; 0");
    js("var outcome = text => { try { (0, eval)(text); return 'ran' } catch (e) { return e.name + ': ' + e.message } }; 0");
    CHECK(holds("outcome(wide) === 'RangeError: Maximum call stack size exceeded.'"));
    bool agrees = true;
    for (int i = 0; i < 400 && agrees; i++) {
        JS_SetMaxStackSize(rt, (128 << 10) + i * 16);
        agrees = holds("outcome(nested) === 'RangeError: Maximum call stack size exceeded.'");
    }
    JS_SetMaxStackSize(rt, JS_DEFAULT_STACK_SIZE);
    CHECK(agrees);
    js("delete globalThis.nested; delete globalThis.wide; delete globalThis.outcome");
}

static void precompiled_builtins_can_be_read(void)
{
    CHECK(holds("[...Iterator.zip([[1, 2], [3, 4]])].join('|') === '1,3|2,4'"));
    CHECK(holds("JSON.stringify([...Iterator.zipKeyed({ a: [1], b: [2] })]) === '[{\"a\":1,\"b\":2}]'"));
    js("globalThis.made = undefined; Array.fromAsync([1, 2], x => x * 2).then(made => { globalThis.made = made }); 0");
    jobs();
    CHECK(holds("made.join() === '2,4'"));
    js("delete globalThis.made");
}

static JSValue run_inside(JSContext *context, JSValueConst this_value, int argc, JSValueConst *argv)
{
    JSValue previous = JS_GetAsyncContext(rt);
    JS_SetAsyncContext(rt, js_dup(argv[0]));
    JSValue result = JS_Call(context, argv[1], JS_UNDEFINED, 0, NULL);
    JS_SetAsyncContext(rt, previous);
    return result;
}

static JSValue run_enter(JSContext *context, JSValueConst this_value, int argc, JSValueConst *argv)
{
    JS_SetAsyncContext(rt, js_dup(argv[0]));
    return JS_UNDEFINED;
}

static void an_error_keeps_its_async_context(void)
{
    static const struct {
        const char *text;
        bool is_inside;
    } programs[] = {
        { "inside(frame, () => { throw 1 })", true },
        { "try { inside(frame, () => { throw 1 }) } finally { inside(other, () => { try { throw 2 } catch {} }) }", true },
        { "try { try { inside(frame, () => { throw 1 }) } finally { [1].map(x => x) } } finally { try { throw 2 } catch {} }", true },
        { "try { null.x } catch { try { inside(frame, () => { throw 1 }) } finally {} }", true },
        { "for (const x of [1]) inside(frame, () => { throw 1 })", true },
        { "for (const x of (function* () { try { yield 1 } finally { inside(other, () => 1) } })()) inside(frame, () => { throw 1 })", true },
        { "inside(other, () => { try { inside(frame, () => { null.x }) } finally {} })", true },
        { "{ using d = { [Symbol.dispose]() {} }; inside(frame, () => { throw 1 }) }", true },
        { "(() => { using d = { [Symbol.dispose]() {} }, e = null; inside(frame, () => { throw 1 }) })()", true },
        { "for (using d of [null]) inside(frame, () => { throw 1 })", true },
        { "{ using d = { [Symbol.dispose]() { throw 2 } }; inside(frame, () => { throw 1 }) }", false },
        { "try { inside(frame, () => { throw 1 }) } catch (e) { throw e }", false },
        { "try { throw 1 } finally { inside(frame, () => 1) }", false },
        { "enter(frame); try { throw 1 } finally { enter(undefined) }", true },
        { "try { throw 1 } finally { enter(frame) }", false },
        { "try { inside(frame, () => { throw 1 }) } finally { null.x }", false },
        { "let kept; try { inside(frame, () => { throw 1 }) } catch (e) { kept = e } throw kept", false },
    };
    JSValue frame = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, ctx->global_obj, "frame", js_dup(frame));
    JS_SetPropertyStr(ctx, ctx->global_obj, "inside", JS_NewCFunction(ctx, run_inside, "inside", 2));
    JS_SetPropertyStr(ctx, ctx->global_obj, "enter", JS_NewCFunction(ctx, run_enter, "enter", 1));
    js("globalThis.other = {}");
    for (size_t i = 0; i < countof(programs); i++) {
        JSValue result = JS_Eval(ctx, programs[i].text, strlen(programs[i].text), "thrown.js", JS_EVAL_TYPE_GLOBAL);
        CHECK(JS_IsException(result));
        JS_SetAsyncContext(rt, JS_UNDEFINED);
        JSValue context = JS_GetExceptionAsyncContext(rt);
        CHECK(JS_IsStrictEqual(ctx, context, programs[i].is_inside ? frame : JS_UNDEFINED));
        JS_FreeValue(ctx, context);
        JS_FreeValue(ctx, JS_GetException(ctx));
    }
    JSValue left = JS_GetExceptionAsyncContext(rt);
    CHECK(JS_IsUndefined(left));
    CHECK(holds("(() => { try { using d = { [Symbol.dispose]() { throw 2 } }; inside(frame, () => { throw 1 }) } catch (e) { return e.error + e.suppressed } })() === 3"));
    CHECK(holds("(() => { try { try { inside(frame, () => { throw 7 }) } finally {} } catch (e) { return e } })() === 7"));
    CHECK(holds("(() => { for (;;) { try { inside(frame, () => { throw 7 }) } finally { break } } return 8 })() === 8"));
    CHECK(holds("[...(function* () { try { inside(frame, () => { throw 7 }) } finally { yield 9; return 1 } })()][0] === 9"));
    JS_FreeValue(ctx, frame);
    js("delete globalThis.frame; delete globalThis.enter; delete globalThis.inside; delete globalThis.other");
}

static JSJobEntry *reaction_of(const char *promise)
{
    JSPromiseData *data = js_promise_of(lk_decode(js(promise)));
    return data ? js_promise_first(data) : NULL;
}

/// Whether an object has a `then` is remembered for its layout. Whoever adds one later is seen by the next promise, and a getter or a
/// proxy is asked once for each promise, at the moment when it is settled. Comes last: a written `then` closes short ways for good.
static void then_is_asked_as_before(void)
{
    js("globalThis.told = []; globalThis.say = x => told.push(x); globalThis.settle = value => Promise.resolve(value).then(x => say(typeof x === 'object' ? 'object' : x));"
       "class Late { x = 1 } class Below extends Late {} globalThis.next = async () => { for (let i = 0; i < 9; i++) await null };"
       "globalThis.result = (async () => {"
       "for (let i = 0; i < 4; i++) { settle({ a: i }); settle(new Late); settle(new Below); settle([i]); settle(Object.create(null)) } await next(); const first = told.splice(0); say(first.length); say(first.every(x => x === 'object')); say('|');"
       "Late.prototype.then = go => go('late'); settle(new Late); settle(new Below); settle({ a: 1 }); await next(); delete Late.prototype.then; settle(new Below); await next(); say('|');"
       "Object.prototype.then = go => go('all'); settle({ a: 1 }); settle([1]); settle(new Below); settle(Object.create(null)); await next(); delete Object.prototype.then; settle({ a: 1 }); await next(); say('|');"
       "for (let i = 0; i < 3; i++) settle({ get then() { say('get'); return i ? go => go('got' + i) : 5 } }); say('sync'); await next(); say('|');"
       "for (const then of [undefined, null, 5, {}, 'text']) settle({ then }); await next(); say('|');"
       "for (let i = 0; i < 2; i++) settle(new Proxy({}, { get(target, name) { say(String(name)); return name === 'then' ? go => go('proxy') : undefined } })); await next(); say('|');"
       "const own = {}; settle(own); own.then = go => go('own'); settle(own); await next(); settle(Object.setPrototypeOf({ a: 1 }, { then: go => go('given') })); await next(); say('|');"
       "for (let i = 0; i < 2; i++) await (async () => ({ get then() { throw 'thrown' } }))().catch(say);"
       "})(); undefined");
    jobs();
    CHECK(holds("told.join(' ') === '20 true | object late late object | object all all all object | get get get sync object got1 got2 | object object object object object | then then proxy proxy | object own given | thrown thrown'"));
    js("delete globalThis.told; delete globalThis.say; delete globalThis.settle; delete globalThis.next; delete globalThis.result");
}

static JSValue collect_now(JSContext *realm, JSValueConst this_value, int argc, JSValueConst *argv)
{
    JS_RunGC(realm->rt);
    return JS_UNDEFINED;
}

static JSValue stop_now(JSContext *realm, JSValueConst this_value, int argc, JSValueConst *argv)
{
    JS_ThrowInternalError(realm, "stopped");
    JS_SetUncatchableError(realm, realm->rt->current_exception);
    return JS_EXCEPTION;
}

/// A promise whose `resolve` and `reject` are kept beside it dies when it is settled and nobody needs it. No collection runs in between.
static void a_settled_promise_is_not_held_by_its_functions(void)
{
    static const struct { const char *way; const char *settle; } cases[] = {
        { "new Kept", "q.resolve(1)" }, { "new Kept", "q.reject(1)" }, { "new Kept", "q.resolve({})" }, { "new Kept", "q.resolve(Promise.resolve(1))" },
        { "new Kept", "q.resolve({ then(go) { go(1) } })" }, { "new Kept", "q.resolve({ get then() { throw 1 } })" }, { "new Kept", "q.resolve(q)" },
        { "new Kept", "q.resolve(1); q.reject(2); q.resolve(3)" }, { "new Kept", "q.reject(1); q.resolve(q)" }, { "beside()", "q.resolve(1)" }, { "beside()", "q.reject(1)" },
    };
    JSValue function = JS_NewCFunction(ctx, collect_now, "collectNow", 0);
    give("collectNow", lk_peek(function));
    JS_FreeValue(ctx, function);
    function = JS_NewCFunction(ctx, stop_now, "stopNow", 0);
    give("stopNow", lk_peek(function));
    JS_FreeValue(ctx, function);
    js("globalThis.told = 0; globalThis.registry = new FinalizationRegistry(() => { told++ });"
       "globalThis.Kept = class extends Promise { static get [Symbol.species]() { return Promise } constructor() { let a, b; super((x, y) => { a = x; b = y }); this.resolve = a; this.reject = b } };"
       "globalThis.beside = () => { const all = Promise.withResolvers(); all.promise.resolve = all.resolve; all.promise.reject = all.reject; return all.promise }; undefined");
    collect();
    jobs();
    for (size_t i = 0; i < countof(cases); i++) {
        char source[300];
        snprintf(source, sizeof(source), "told = 0; (() => { let q = %s; registry.register(q, 0); Promise.prototype.then.call(q, () => {}, () => {}); %s })()", cases[i].way, cases[i].settle);
        CHECK(js(source) != LK_EMPTY);
        jobs();
        CHECK(holds("told === 1"));
    }
    js("told = 0; globalThis.functions = []; (() => { const q = new Promise((...both) => { functions = both }); registry.register(q, 0) })()");
    jobs();
    CHECK(holds("told === 0"));
    js("functions[0](1)");
    jobs();
    CHECK(holds("told === 1 && functions[0](2) === undefined && functions[1](3) === undefined"));
    js("functions = null; told = 0; (() => { let only; const q = new Promise(a => { only = a }); registry.register(q, 0); q.only = only; only(1) })()");
    jobs();
    CHECK(holds("told === 1"));

    js("told = 0; globalThis.seen = []; (() => { const q = new Kept; registry.register(q, 0); let { resolve, reject } = q; const waits = Promise.prototype.then.call(q, x => seen.push(x), x => seen.push(x)); globalThis.box = { q, resolve, reject } })()");
    js("box.resolve({ get then() { box.resolve('again'); box.reject('again'); box = null; collectNow(); return undefined }, value: 5 }); collectNow()");
    jobs();
    CHECK(holds("told === 1 && seen.length === 1 && seen[0].value === 5"));

    js("told = 0; globalThis.box = new Kept; registry.register(box, 0); undefined");
    CHECK(js("box.resolve({ get then() { stopNow() } })") == LK_EMPTY && JS_IsUncatchableError(rt->current_exception));
    JS_FreeValue(ctx, JS_GetException(ctx));
    size_t mark = lk_scope_open(runtime);
    CHECK(JS_PromiseState(ctx, lk_decode(js("box"))) == JS_PROMISE_PENDING);
    lk_scope_close(runtime, mark);
    js("box.resolve(1); box = null");
    jobs();
    CHECK(holds("told === 1"));
    for (const char *name = "told\0registry\0Kept\0beside\0functions\0seen\0box\0collectNow\0stopNow\0"; *name; name += strlen(name) + 1) {
        char source[60];
        snprintf(source, sizeof(source), "delete globalThis.%s", name);
        js(source);
    }
}

static void a_waiting_function_needs_no_resolving_functions(void)
{
    js("globalThis.waited = new Promise(go => { globalThis.go = go }); globalThis.result = (async () => await waited + 1)(); undefined");
    JSJobEntry *reaction = reaction_of("waited");
    CHECK(reaction && js_async_handler_of(reaction) && JS_IsUndefined(reaction->argv[0]));
    js("globalThis.other = new Promise(() => {}); globalThis.derived = other.then(x => x); undefined");
    reaction = reaction_of("other");
    CHECK(reaction && JS_IsStrictEqual(ctx, reaction->argv[0], lk_decode(js("derived"))));
    js("go(1)");
    jobs();
    CHECK(JS_PromiseState(ctx, lk_decode(js("result"))) == JS_PROMISE_FULFILLED);
    js("result.then(value => { result = value }); undefined");
    jobs();
    CHECK(holds("result === 2"));
    js("delete globalThis.waited; delete globalThis.go; delete globalThis.result; delete globalThis.other; delete globalThis.derived");
}

static size_t blocks_freed;

static void count_freed_block(JSRuntime *runtime, void *block)
{
    blocks_freed++;
}

/// How many blocks were ever asked for, but for a number that stays the same while count_freed_block() is the hook.
static size_t blocks_asked_for(void)
{
    return rt->malloc_state.malloc_count + blocks_freed;
}

static JSValue note_blocks(JSContext *realm, JSValueConst this_value, int argc, JSValueConst *argv)
{
    return JS_NewInt64(realm, blocks_asked_for());
}

/// A function that has waited once waits again without asking for memory: for a value, a settled promise and one that settles later.
static void an_await_asks_for_no_block(void)
{
    JSValue function = JS_NewCFunction(ctx, note_blocks, "noteBlocks", 0);
    give("noteBlocks", lk_peek(function));
    JS_FreeValue(ctx, function);
    JSFreeHook *hook = rt->free_hook;
    rt->free_hook = count_freed_block;
    static const char *const waits[] = { "1", "settled" };
    for (size_t i = 0; i < countof(waits); i++) {
        char source[400];
        snprintf(source, sizeof(source), "globalThis.settled = Promise.resolve(1); globalThis.found = [0, 0];"
            "(async () => { for (let i = 0; i < 40; i++) { await %s; if (i > 9) found[i === 10 ? 0 : 1] = noteBlocks() } })(); undefined", waits[i]);
        js(source);
        jobs();
        CHECK(holds("found[0] > 0 && found[0] === found[1]"));
    }
    JSValue gates[16], list = JS_NewArray(ctx);
    for (uint32_t i = 0; i < countof(gates); i++) {
        gates[i] = js_promise_new_plain(ctx);
        JS_SetPropertyUint32(ctx, list, i, js_dup(gates[i]));
    }
    give("gates", lk_peek(list));
    JS_FreeValue(ctx, list);
    js("globalThis.passed = 0; (async () => { for (let i = 0; i < 16; i++) { await gates[i]; passed++ } })(); undefined");
    size_t asked_for = 0;
    for (size_t i = 0; i < countof(gates); i++) {
        if (i == 8)
            asked_for = blocks_asked_for();
        fulfill_or_reject_promise(ctx, gates[i], JS_TRUE, false);
        jobs();
        JS_FreeValue(ctx, gates[i]);
    }
    CHECK(blocks_asked_for() == asked_for);
    CHECK(holds("passed === 16"));
    rt->free_hook = hook;
    size_t before = rt->malloc_state.malloc_count;
    JSValue promise = js_promise_new_plain(ctx);
    size_t of_promise = rt->malloc_state.malloc_count - before;
    give("promise", lk_peek(promise));
    js("globalThis.wait = async () => { await promise }; wait(); undefined");
    JSJobEntry *job = js_promise_first(js_promise_of(promise));
    CHECK(of_promise > 0 && job && js_async_handler_of(job) && (JSAsyncJob *)job == &js_async_handler_of(job)->job);
    fulfill_or_reject_promise(ctx, promise, JS_TRUE, false);
    CHECK(list_entry(rt->job_list.prev, JSJobEntry, link) == job && !js_promise_first(js_promise_of(promise)));
    JS_FreeValue(ctx, promise);
    jobs();
    js("delete globalThis.noteBlocks; delete globalThis.settled; delete globalThis.gates; delete globalThis.passed; delete globalThis.found; delete globalThis.promise; delete globalThis.wait");
}

/// A value that only its `await` holds dies after the step that got it, so its registry is told after what the step has queued.
static void an_awaited_value_dies_after_its_step(void)
{
    js("globalThis.told = []; globalThis.registry = new FinalizationRegistry(name => told.push(name));"
       "const made = name => { const value = { name }; registry.register(value, 'gone ' + name); return value };"
       "(async () => { for (const name of ['a', 'b']) { await new Promise(go => go(made(name))); Promise.resolve().then(() => told.push('queued ' + name)); told.push('step ' + name) } })();"
       "(async () => { try { await Promise.reject(made('c')) } catch { Promise.resolve().then(() => told.push('queued c')) } })(); undefined");
    jobs();
    LkValue seen = js("told.join()");
    const char *text = JS_ToCString(ctx, lk_decode(seen));
    CHECK(!strcmp(text, "step a,queued a,step b,gone a,queued c,gone c,queued b,gone b"));
    JS_FreeCString(ctx, text);
    js("delete globalThis.told; delete globalThis.registry");
}

/// Nobody holds the unregister token of an entry for it, whatever the token has to do with the target. So the target dies, and the registry is
/// told, as without a token.
static void a_registry_does_not_hold_its_tokens(void)
{
    static const char *const forms[] = {
        "registry.register(target, i)",
        "registry.register(target, i, target)",
        "registry.register(target, i, {})",
        "registry.register(target, i, { target })",
        "const token = { target }; target.token = token; registry.register(target, i, token)",
        "const token = {}; token.deep = [new Map([[1, () => target]])]; registry.register(target, i, token)",
        "registry.register(target, i, Symbol('token'))",
        "target.token = Symbol('token'); registry.register(target, i, target.token)",
        "ownTokens.push({}); registry.register(target, i, ownTokens.at(-1))",
        "ownTokens.push(Symbol('token')); registry.register(target, i, ownTokens.at(-1))",
        "registry.register(target, i, ownTokens)",
        "registry.register(target, i, registry)",
        "target.self = target; registry.register(target, i, target)",
        "registry.register(target, i, target); registry.unregister(target); registry.register(target, i, target)",
        "other.register(target, 0, target); registry.register(target, i, target); other.unregister(target)",
        "other.register(target, 0, {}); registry.register(target, i, target)",
    };
    for (size_t i = 0; i < countof(forms); i++) {
        char source[600];
        snprintf(source, sizeof(source), "globalThis.told = []; globalThis.ownTokens = []; globalThis.registry = new FinalizationRegistry(i => told.push(i)); globalThis.other = new FinalizationRegistry(() => {});"
            "globalThis.weak = Array.from({ length: 50 }, (_, i) => { const target = {}; %s; return new WeakRef(target) }); undefined", forms[i]);
        CHECK(js(source) != LK_EMPTY);
        collect();
        jobs();
        bool is_right = holds("told.sort((a, b) => a - b).join() === Array.from({ length: 50 }, (_, i) => i).join() && weak.every(w => !w.deref())");
        CHECK(is_right);
        if (!is_right)
            printf("     with %s\n", forms[i]);
    }
    js("delete globalThis.told; delete globalThis.ownTokens; delete globalThis.registry; delete globalThis.other; delete globalThis.weak");
}

static void entries_are_found_by_a_living_token(void)
{
    js("globalThis.told = []; globalThis.registry = new FinalizationRegistry(name => told.push(name)); globalThis.other = new FinalizationRegistry(name => told.push('other ' + name));"
       "globalThis.token = {}; globalThis.sign = Symbol(); globalThis.targets = Array.from({ length: 100 }, () => ({})); undefined");
    CHECK(holds("!registry.unregister(token) && !registry.unregister(sign)"));
    js("targets.forEach((target, i) => { registry.register(target, i, i % 3 ? token : sign); other.register(target, i, token) }); targets.length = 50");
    collect();
    jobs();
    CHECK(holds("told.length === 100 && told.filter(name => typeof name === 'number').sort((a, b) => a - b).join() === Array.from({ length: 50 }, (_, i) => i + 50).join()"));
    CHECK(holds("told = [], registry.unregister(token) && !registry.unregister(token) && registry.unregister(sign) && !registry.unregister(sign)"));
    js("targets.length = 0");
    collect();
    jobs();
    CHECK(holds("told.length === 50 && told.every(name => String(name).startsWith('other'))"));
    CHECK(holds("!other.unregister(token) && !other.unregister({})"));

    js("told = []; targets = [{}, {}]; registry.register(targets[0], 'first', targets[1]); registry.register(targets[1], 'second', targets[0])");
    CHECK(holds("registry.unregister(targets[1]) && !registry.unregister(targets[1])"));
    js("targets.shift()");
    collect();
    jobs();
    CHECK(holds("told.length === 0"));
    js("targets.length = 0");
    collect();
    jobs();
    CHECK(holds("told.join() === 'second'"));
    js("delete globalThis.told; delete globalThis.registry; delete globalThis.other; delete globalThis.token; delete globalThis.sign; delete globalThis.targets");
}

/// The memory of a dead token is used again for the next objects. None of them is taken for it.
static void a_dead_token_is_never_found_again(void)
{
    js("globalThis.told = 0; globalThis.registry = new FinalizationRegistry(() => { told++ }); globalThis.targets = []; globalThis.tokens = [];"
       "for (let i = 0; i < 300; i++) { const token = i % 2 ? {} : Symbol(i); targets.push({}); tokens.push(new WeakRef(token)); registry.register(targets[i], i, token) }");
    collect();
    jobs();
    CHECK(holds("told === 0 && tokens.every(token => !token.deref())"));
    CHECK(holds("Array.from({ length: 2000 }, (_, i) => i % 2 ? {} : Symbol(i)).every(next => !registry.unregister(next))"));
    js("targets.length = 100");
    collect();
    jobs();
    CHECK(holds("told === 200"));
    js("delete globalThis.told; delete globalThis.registry; delete globalThis.targets; delete globalThis.tokens");
}

static void a_registry_that_dies_before_its_tokens(void)
{
    js("globalThis.told = []; globalThis.token = {}; globalThis.targets = [{}, {}, {}];"
       "(() => { const gone = new FinalizationRegistry(() => told.push('never')); targets.forEach(target => { gone.register(target, 0, token); gone.register(target, 0, target) }) })()");
    collect();
    js("globalThis.registry = new FinalizationRegistry(name => told.push(name)); targets.forEach((target, i) => registry.register(target, i, token))");
    CHECK(holds("registry.unregister(token) && targets.every(target => !registry.unregister(target))"));
    js("targets.forEach((target, i) => registry.register(target, i, target)); delete globalThis.token; targets.length = 0");
    collect();
    jobs();
    CHECK(holds("told.sort().join() === '0,1,2'"));
    js("delete globalThis.told; delete globalThis.registry; delete globalThis.targets");
}

static void a_cleanup_uses_the_token_again(void)
{
    js("globalThis.told = []; globalThis.token = {};"
       "globalThis.registry = new FinalizationRegistry(name => { told.push(name, registry.unregister(token)); if (told.length < 8) for (const next of ['x', 'y']) registry.register({}, next, token) });"
       "registry.register({}, 'first', token); undefined");
    for (int i = 0; i < 4; i++) {
        collect();
        jobs();
    }
    CHECK(holds("told.length >= 8 && told[0] === 'first' && told[1] === false"));
    CHECK(holds("!registry.unregister(token)"));
    js("delete globalThis.told; delete globalThis.registry; delete globalThis.token");
}

/// Without memory an entry is made whole or not at all.
static void an_entry_without_memory(void)
{
    js("globalThis.told = 0; globalThis.registry = new FinalizationRegistry(() => { told++ }); globalThis.token = {}; globalThis.target = {};"
       "globalThis.enter = (() => { const { register } = registry; return () => register.call(registry, target, 1, token) })(); enter(); registry.unregister(token)");
    LkValue enter = js("enter");
    int made = 0;
    for (int room = 0; room < 400; room += 8) {
        js_flush_block_caches(rt);
        JS_SetMemoryLimit(rt, rt->malloc_state.malloc_size + room);
        JSValue result = JS_Call(ctx, lk_decode(enter), JS_UNDEFINED, 0, NULL);
        JS_SetMemoryLimit(rt, 0);
        bool is_made = !JS_IsException(result);
        if (!is_made)
            JS_FreeValue(ctx, JS_GetException(ctx));
        made += is_made;
        CHECK(holds(is_made ? "registry.unregister(token)" : "!registry.unregister(token)"));
    }
    CHECK(made > 0 && made < 50);
    js("delete globalThis.told; delete globalThis.registry; delete globalThis.token; delete globalThis.target; delete globalThis.enter");
}

/// Entries that are there when the realm ends: a target and a token that live, are the same, or hold each other.
static void entries_that_are_left_at_the_end(void)
{
    js("globalThis.leftRegistry = new FinalizationRegistry(() => {}); globalThis.left = [{}, {}, {}, Symbol()]; left[1].x = left[2]; left[2].x = left[1];"
       "for (const target of left) for (const token of left) leftRegistry.register(target, 0, token)");
    CHECK(holds("left.length === 4"));
}

/// One place for all that a function waits for: values, promises, rejections, one after the other and mixed with `then()` of others. The order is that of the stock Bun.
static void a_function_waits_again_and_again(void)
{
    js("globalThis.told = []; globalThis.say = x => told.push(x);"
       "globalThis.gate = Promise.withResolvers();"
       "globalThis.run = async name => { say(name + await 1); try { await Promise.reject('no') } catch (e) { say(name + e) } say(name + await gate.promise);"
       "  try { await gate.promise.then(() => { throw 'late' }) } catch (e) { say(name + e) } for await (const x of [2, Promise.resolve(3)]) say(name + x);"
       "  for await (const x of (async function* () { yield* [4]; try { yield await 5 } finally { await 6; say(name + 'f') } })()) { say(name + x); if (x === 5) break }"
       "  { await using d = { async [Symbol.asyncDispose]() { await 0; say(name + 'd') } }; await d } return (await Array.fromAsync([7, Promise.resolve(8)])).join() };"
       "globalThis.all = Promise.all([run('a'), run('b')]).then(x => say(x.join('/'))); gate.promise.then(() => say('then')); undefined");
    jobs();
    CHECK(holds("told.join() === 'a1,b1,ano,bno'"));
    js("gate.resolve('G')");
    jobs();
    CHECK(holds("told.join() === 'a1,b1,ano,bno,then,aG,bG,alate,blate,a2,b2,a3,b3,a4,b4,a5,b5,af,bf,ad,bd,7,8/7,8'"));
    js("delete globalThis.told; delete globalThis.say; delete globalThis.run; delete globalThis.gate; delete globalThis.all");
}

static void a_reaction_is_the_job_that_it_becomes(void)
{
    const size_t *blocks = &rt->malloc_state.malloc_count;
    JSValue handler = lk_dup(js("(function () {})"));
    JSValueConst handlers[2] = { handler, handler }, nowhere[2] = { JS_UNDEFINED, JS_UNDEFINED };
    JS_FreeValue(ctx, js_promise_new_plain(ctx));
    for (int i = 0; i < 9; i++)
        JS_FreeValue(ctx, JS_Call(ctx, handler, JS_UNDEFINED, 0, NULL));
    collect();
    size_t before = *blocks;
    JSValue object = JS_NewObjectProtoClass(ctx, ctx->class_proto[JS_CLASS_PROMISE], JS_CLASS_OBJECT);
    size_t of_object = *blocks - before;
    before = *blocks;
    JSValue promise = js_promise_new_plain(ctx);
    CHECK(*blocks - before == of_object);
    before = *blocks;
    CHECK(perform_promise_then(ctx, promise, handlers, nowhere) == 0 && *blocks - before == 1);
    JSJobEntry *reaction = js_promise_first(js_promise_of(promise));
    fulfill_or_reject_promise(ctx, promise, JS_TRUE, false);
    CHECK(*blocks - before == 1 && !js_promise_first(js_promise_of(promise)));
    CHECK(list_entry(rt->job_list.prev, JSJobEntry, link) == reaction);
    jobs();
    CHECK(*blocks == before);
    JS_FreeValue(ctx, promise);
    JS_FreeValue(ctx, object);
    JS_FreeValue(ctx, handler);
}

/// The death of a handler that the outcome does not need is told after all reactions of its promise.
static void a_handler_that_dies_is_told_last(void)
{
    js("globalThis.told = []; globalThis.registry = new FinalizationRegistry(name => told.push(name));"
       "(() => { const { promise, resolve } = Promise.withResolvers();"
       "  for (let i = 0; i < 9; i++) { let handler = () => {}; registry.register(handler, 'gone' + i); promise.then(() => told.push(i), handler); handler = null }"
       "  resolve() })();"
       "(() => { const { promise, reject } = Promise.withResolvers();"
       "  let handler = () => {}; registry.register(handler, 'lost'); promise.then(handler, () => told.push('a')); handler = null;"
       "  promise.catch(() => told.push('b')); reject() })()");
    jobs();
    CHECK(holds("told.join() === '0,1,2,3,4,5,6,7,8,gone0,gone1,gone2,gone3,gone4,gone5,gone6,gone7,gone8,a,b,lost'"));
    js("delete globalThis.told; delete globalThis.registry");
}

static void a_promise_is_complete_from_the_start(void)
{
    CHECK(holds("(() => { const all = []; for (let i = 0; i < 300; i++) { const p = new Promise(() => {}); all.push(p, p.then(() => {}), Promise.withResolvers().promise) } return all.length === 900 })()"));
    collect();
    CHECK(holds("(() => { try { Promise.prototype.then.call({}) } catch (e) { return e instanceof TypeError } })()"));
}

/// Promises of the class itself are born from a shape that their realm keeps. Nobody can tell them from others.
static void plain_promises_share_the_shape_that_is_kept(void)
{
    js("globalThis.born = [new Promise(() => {}), Promise.resolve(1), Promise.reject(2), (async () => {})(), Promise.withResolvers().promise, Promise.resolve().then(() => {}), Promise.all([])]; born[2].catch(() => {}); undefined");
    CHECK(ctx->promise_shape && ctx->promise_shape->is_hashed && ctx->promise_shape->prop_count == 0);
    CHECK(ctx->promise_shape->proto == JS_VALUE_GET_OBJ(ctx->class_proto[JS_CLASS_PROMISE]));
    CHECK(holds("born.every(p => p instanceof Promise && Object.getPrototypeOf(p) === Promise.prototype && Object.isExtensible(p) && Reflect.ownKeys(p).length === 0 && String(p) === '[object Promise]')"));
    js("born[0].a = 1; Object.freeze(born[1]); Object.setPrototypeOf(born[3], null); undefined");
    CHECK(ctx->promise_shape->prop_count == 0 && holds("Reflect.ownKeys(new Promise(() => {})).length === 0 && Object.isExtensible(Promise.resolve(1)) && Promise.resolve(1) instanceof Promise"));
    js("globalThis.Mine = class extends Promise {}; undefined");
    CHECK(holds("new Mine(() => {}) instanceof Mine && Mine.resolve(1) instanceof Mine && Object.getPrototypeOf(Reflect.construct(Promise, [() => {}], Mine)) === Mine.prototype"));
    CHECK(holds("(() => { for (let i = 0; i < 1000; i++) { const p = new Promise(() => {}); for (let k = 0; k < i % 12; k++) p['k' + k] = k; if (Object.keys(p).length !== i % 12 || p.k3 !== (i % 12 > 3 ? 3 : undefined)) return false } return true })()"));
    CHECK(!ctx->promise_shape || ctx->promise_shape->prop_size <= JS_PROPS_INSIDE_MAX);
#ifndef FORCE_GC_AT_MALLOC
    bool keeps_shapes = rt->keeps_shapes;
    rt->keeps_shapes = true;
    for (int i = 0; i < 400; i++) {
        JSValue promise = js_promise_new_plain(ctx);
        for (int k = 0; k < 10; k++) {
            char name[8];
            snprintf(name, sizeof(name), "k%d", k);
            JS_DefinePropertyValueStr(ctx, promise, name, js_int32(k), JS_PROP_C_W_E);
        }
        JS_FreeValue(ctx, promise);
    }
    JSValue roomy = js_promise_new_plain(ctx);
    CHECK(!ctx->promise_shape && JS_VALUE_GET_OBJ(roomy)->shape->prop_size > JS_PROPS_INSIDE_MAX);
    JS_FreeValue(ctx, roomy);
    js("(() => { for (let i = 0; i < 10000; i++) Promise.resolve(i) })()");
    CHECK(ctx->promise_shape && ctx->promise_shape->prop_size <= JS_PROPS_INSIDE_MAX);
    rt->keeps_shapes = keeps_shapes;
#endif

    JSContext *other = JS_NewContext(rt);
    JSValue global = JS_GetGlobalObject(other), theirs = JS_Eval(other, "Promise.resolve(3)", 18, "other", 0);
    CHECK(other->promise_shape && other->promise_shape != ctx->promise_shape);
    give("theirs", lk_own(ctx, theirs));
    CHECK(holds("!(theirs instanceof Promise) && !(Object.getPrototypeOf(theirs) === Promise.prototype)"));
    JS_FreeValue(other, global);
    JS_FreeContext(other);
    CHECK(holds("typeof theirs.then === 'function'"));
    js("theirs = born = undefined");
    collect();

    js_free_shape_null(rt, ctx->promise_shape);
    ctx->promise_shape = NULL;
    int failures = 0;
    for (size_t limit = 1; limit < 40; limit++) {
        JS_SetMemoryLimit(rt, rt->malloc_state.malloc_size + limit * 16);
        JSValue promise = js_promise_new_plain(ctx);
        JS_SetMemoryLimit(rt, 0);
        failures += JS_IsException(promise);
        if (JS_IsException(promise))
            JS_FreeValue(ctx, JS_GetException(ctx));
        JS_FreeValue(ctx, promise);
    }
    CHECK(failures > 0);
    CHECK(holds("Promise.resolve(1) instanceof Promise"));
    js("delete globalThis.Mine; delete globalThis.born; delete globalThis.theirs");
}

/// One that waits, two, a function and a reaction in both orders, and a handler that dies because the outcome does not need it.
static void whoever_waits_goes_on_in_order(void)
{
    js("globalThis.seen = []; globalThis.registry = new FinalizationRegistry(what => seen.push(what));"
       "globalThis.each = (outcome, ...kinds) => { const { promise, resolve, reject } = Promise.withResolvers();"
       "  for (const [i, kind] of kinds.entries()) kind === 'await' ? (async () => { try { seen.push(i + ':' + await promise) } catch (e) { seen.push(i + '!' + e) } })()"
       "    : promise.then(v => seen.push(i + ':' + v), e => seen.push(i + '!' + e)); outcome === 'yes' ? resolve('v') : reject('e') }; undefined");
    static const char *const waits[] = { "'await'", "'then'", "'await', 'then'", "'then', 'await'", "'await', 'await', 'await'", "'then', 'then', 'then'", "'then', 'await', 'then', 'await'" };
    for (size_t i = 0; i < countof(waits); i++) {
        for (int is_rejected = 0; is_rejected < 2; is_rejected++) {
            char source[200];
            snprintf(source, sizeof(source), "seen.length = 0; each('%s', %s)", is_rejected ? "no" : "yes", waits[i]);
            js(source);
            jobs();
            snprintf(source, sizeof(source), "seen.join() === [%s].map((_, i) => i + '%s').join()", waits[i], is_rejected ? "!e" : ":v");
            CHECK(holds(source));
        }
    }
    js("seen.length = 0; (() => { const { promise, resolve } = Promise.withResolvers(); let unused = () => {}; registry.register(unused, 'gone'); promise.then(v => seen.push(v), unused); unused = null; resolve('v') })(); undefined");
    jobs();
    CHECK(holds("seen.join() === 'v,gone'"));
    js("seen.length = 0; (() => { const { promise, resolve } = Promise.withResolvers(); (async () => { seen.push((await promise).name) })(); resolve({ name: 'held' }) })(); undefined");
    collect();
    jobs();
    CHECK(holds("seen.join() === 'held'"));
    js("delete globalThis.seen; delete globalThis.registry; delete globalThis.each");
}

/// The job of `return promise` in an async function asks for one block, the reaction: no resolving functions, no second promise.
static void a_plain_promise_is_followed_directly(void)
{
    const size_t *blocks = &rt->malloc_state.malloc_count;
    js("globalThis.inner = new Promise(go => { globalThis.go = go }); globalThis.outer = new Promise(() => {}); globalThis.follow = Promise.prototype.then; undefined");
    CHECK(js_promise_follows_std(ctx, lk_decode(js("inner"))));
    JSValue arguments[3] = { lk_dup(js("outer")), lk_dup(js("inner")), lk_dup(js("follow")) };
    size_t before = *blocks;
    CHECK(JS_IsUndefined(js_promise_resolve_thenable_job(ctx, 3, vc(arguments))) && *blocks - before == 1);
    for (int i = 0; i < 3; i++)
        JS_FreeValue(ctx, arguments[i]);
    js("globalThis.seen = []; outer.then(value => seen.push(value)); go({ then(settle) { seen.push('asked'); settle('done') } })");
    jobs();
    CHECK(holds("seen.join() === 'asked,done'"));
    js("delete globalThis.inner; delete globalThis.go; delete globalThis.outer; delete globalThis.follow; delete globalThis.seen");
}

/// Whatever a script can change about a promise is seen by the next `await`, `then()` and `return`, as in the stock Bun.
/// Without memory for the reaction the promise that follows is rejected, as when `then` throws, and the job itself does not fail.
static void a_promise_that_cannot_be_followed_rejects(void)
{
    js("globalThis.inner = new Promise(() => {}); globalThis.outer = new Promise(() => {}); globalThis.follow = Promise.prototype.then; undefined");
    JSValue arguments[3] = { lk_dup(js("outer")), lk_dup(js("inner")), lk_dup(js("follow")) };
    JS_SetMemoryLimit(rt, 1);
    JSValue result = js_promise_resolve_thenable_job(ctx, 3, vc(arguments));
    JS_SetMemoryLimit(rt, 0);
    CHECK(JS_IsUndefined(result) && !JS_HasException(ctx));
    CHECK(JS_PromiseState(ctx, arguments[0]) == JS_PROMISE_REJECTED && JS_PromiseState(ctx, arguments[1]) == JS_PROMISE_PENDING);
    for (int i = 0; i < 3; i++)
        JS_FreeValue(ctx, arguments[i]);
    js("delete globalThis.inner; delete globalThis.outer; delete globalThis.follow");
}

static int64_t blocks_in_use(void)
{
    JSMemoryUsage usage;
    JS_ComputeMemoryUsage(rt, &usage);
    return usage.memory_used_count;
}

/// The state of a promise is no block, and its two resolving functions share one.
static void a_promise_is_counted_as_it_lies(void)
{
    for (int first = 0; first < 2; first++) {
        JSValue settle[2], promise = JS_NewPromiseCapability(ctx, settle);
        int64_t before = blocks_in_use();
        js_promise_of(promise)->is_handled = true;
        int64_t with_both = blocks_in_use();
        CHECK(with_both == before);
        JS_FreeValue(ctx, settle[first]);
        int64_t with_one = blocks_in_use();
        JS_FreeValue(ctx, settle[1 - first]);
        CHECK(with_one - blocks_in_use() == with_both - with_one + 1);
        JS_FreeValue(ctx, promise);
    }
}

static void changed_promises_are_asked_again(void)
{
    static const char *const same[] = { "promise", "Object.freeze(promise)", "Object.assign(promise, { x: 1 })" };
    static const char *const other[] = { "Object.assign(promise, { constructor: Promise })", "Object.setPrototypeOf(promise, null)", "Object.setPrototypeOf(promise, Object.create(Promise.prototype))",
        "new (class extends Promise {})(() => {})", "new Proxy(promise, {})", "({ then() {} })", "1" };
    char text[300];
    for (size_t i = 0; i < countof(same); i++) {
        snprintf(text, sizeof(text), "(() => { const promise = Promise.resolve(1); return %s })()", same[i]);
        CHECK(js_promise_follows_std(ctx, lk_decode(js(text))));
    }
    for (size_t i = 0; i < countof(other); i++) {
        snprintf(text, sizeof(text), "(() => { const promise = Promise.resolve(1); return %s })()", other[i]);
        CHECK(!js_promise_follows_std(ctx, lk_decode(js(text))));
    }
    js("globalThis.note = []; globalThis.original = { then: Promise.prototype.then, constructor: Promise, species: Object.getOwnPropertyDescriptor(Promise, Symbol.species) }; undefined");
    static const char *const changes[][2] = {
        { "Object.defineProperty(Promise.prototype, 'constructor', { configurable: true, get() { note.push('constructor'); return Promise } })", "constructor,constructor,constructor,constructor/5,5,5" },
        { "Promise.prototype.constructor = class Other extends Promise { constructor(run) { super(run); note.push('made') } }", "made,made,made,made/5,5,5" },
        { "delete Promise.prototype.constructor", "/5,5,5" },
        { "Object.defineProperty(Promise, Symbol.species, { configurable: true, get() { note.push('species'); return Promise } })", "species,species,species/5,5,5" },
        { "Object.defineProperty(Promise, Symbol.species, { configurable: true, get: undefined })", "/5,5,5" },
        { "Promise.prototype.then = function (...given) { note.push('then'); return original.then.apply(this, given) }", "then,then,then/5,5,5" },
        { "Object.defineProperty(Promise.prototype, 'then', { configurable: true, get() { note.push('read'); return original.then } })", "read,read,read/5,5,5" },
    };
    for (size_t i = 0; i < countof(changes); i++) {
        js("note.length = 0; globalThis.got = []; globalThis.settled = Promise.resolve(5); undefined");
        js(changes[i][0]);
        js("(async () => { got.push(await settled) })(); (async () => settled)().then(value => got.push(value)); settled.then(value => got.push(value)); undefined");
        jobs();
        js("Object.defineProperty(Promise.prototype, 'then', { configurable: true, enumerable: false, writable: true, value: original.then });"
           "Object.defineProperty(Promise.prototype, 'constructor', { configurable: true, enumerable: false, writable: true, value: original.constructor });"
           "Object.defineProperty(Promise, Symbol.species, original.species); undefined");
        give("expected", lk_own(ctx, JS_NewString(ctx, changes[i][1])));
        CHECK(holds("note.join() + '/' + got.join() === expected"));
        CHECK(ctx->std_promise_then + ctx->std_promise_species == 1);
        ctx->std_promise_then = ctx->std_promise_species = true;
    }
    CHECK(js_promise_follows_std(ctx, lk_decode(js("settled"))));
    js("delete globalThis.note; delete globalThis.original; delete globalThis.got; delete globalThis.settled");
}

/// The expected order is that of the stock Bun.
static void promises_settle_in_the_order_of_bun(void)
{
    js("(() => {\n"
       "globalThis.log = [];\n"
       "const say = x => log.push(x);\n"
       "const thenable = { then(r) { say(\"t\"); r(\"th\") } };\n"
       "const failing = { get then() { throw \"g\" } };\n"
       "class Own extends Promise {}\n"
       "(async () => { say(\"a1\"); await 1; say(\"a2\"); await null; say(\"a3\"); say(await Promise.resolve(\"a4\")); say(await thenable); try { await failing } catch (e) { say(e) } })();\n"
       "(async () => { try { await Promise.reject(\"b1\") } catch (e) { say(e) } finally { say(\"b2\") } return \"b3\" })().then(say);\n"
       "(async () => Promise.resolve(\"c1\"))().then(say);\n"
       "Promise.resolve(\"d1\").then(say).then(() => { throw \"d2\" }).then(say, e => { say(e); return thenable }).then(say);\n"
       "Promise.reject(\"e1\").then(say).catch(say).finally(() => say(\"e2\"));\n"
       "Own.resolve(\"f1\").then(say);\n"
       "say(Own.resolve(1).then(x => x) instanceof Own);\n"
       "const self = Promise.resolve().then(() => self); self.catch(e => say(e.name));\n"
       "const own = (async () => { await 0; return own })(); own.catch(e => say(e.name + 2));\n"
       "(async () => { for await (const x of [1, Promise.resolve(2)]) say(\"g\" + x) })();\n"
       "Promise.all([1, (async () => 2)(), thenable]).then(x => say(x.join(\"+\")));\n"
       "new Promise((r, j) => { r(\"h1\"); j(\"h2\"); r(\"h3\") }).then(say);\n"
       "})()");
    jobs();
    CHECK(holds("log.join(' ') === 'a1 true a2 b1 b2 d1 f1 t h1 a3 b3 e1 TypeError TypeError2 g1 a4 c1 d2 e2 1+2+th t t g2 th th g'"));
    js("delete globalThis.log");
}

/// The expected order is what the stock Bun prints for the same program.
static void finally_takes_the_short_way_of_bun(void)
{
    js("(() => {\n"
       "globalThis.log = [];\n"
       "const say = x => { log.push(x) }, both = (n, p) => p.then(v => say(n + v), e => say(n + '!' + (e.name ?? e)));\n"
       "(async () => { for (let i = 1; i < 7; i++) { await 0; say(i) } })();\n"
       "const from = { a: () => 1, b: () => Promise.resolve(2), c: () => ({ then(r) { say('t'); r(3) } }), d: () => { throw 'd' }, e: () => Promise.reject('e'), f: () => ({ get then() { throw 'f' } }), g: () => ({ then(r, j) { j('g') } }) };\n"
       "for (const n in from) both(n, Promise.resolve(0).finally(from[n]));\n"
       "both('h', Promise.reject('h').finally(() => {}));\n"
       "})()");
    jobs();
    CHECK(holds("log.join(' ') === '1 t 2 a0 d!d f!f h!h 3 b0 c0 e!e g!g 4 5 6'"));
    js("delete globalThis.log");
}

static void finally_without_a_species_makes_a_plain_promise(void)
{
    js("globalThis.ended = Object.assign(Promise.resolve(3), { constructor: { [Symbol.species]: undefined } }).finally(() => {}); globalThis.got = 0; ended.then(value => { got = value })");
    jobs();
    CHECK(holds("got === 3 && ended.constructor === Promise"));
    js("delete globalThis.ended; delete globalThis.got");
}

static void give_a_promise_of(const char *name, JSContext *realm)
{
    JSValue global = JS_GetGlobalObject(realm);
    JS_SetPropertyStr(ctx, lk_decode(js("globalThis")), name, JS_GetPropertyStr(realm, global, "Promise"));
    JS_FreeValue(realm, global);
}

/// Each in a realm of its own, because what is lost stays lost. `finally()` takes two jobs on the short way and four on that of the
/// specification.
static void whoever_writes_to_the_promise_loses_the_short_way(void)
{
    static const struct { const char *text; int jobs; } writes[] = {
        { "0", 2 },
        { "Object.defineProperty(P.prototype, 'then', Object.getOwnPropertyDescriptor(P.prototype, 'then'))", 2 },
        { "Object.defineProperty(P.prototype, 'constructor', { value: P })", 2 },
        { "Object.defineProperty(P, Symbol.species, Object.getOwnPropertyDescriptor(P, Symbol.species))", 2 },
        { "P.prototype.catch = P.prototype.catch; P.prototype.other = 1; class S extends P {}; S.resolve(1).then()", 2 },
        { "P.prototype.then = P.prototype.then", 4 },
        { "P.prototype.constructor = P", 4 },
        { "Object.defineProperty(P.prototype, 'then', { enumerable: true })", 4 },
        { "{ const { then } = P.prototype; delete P.prototype.then; P.prototype.then = then }", 4 },
        { "{ const first = Object.getOwnPropertyDescriptor(P, Symbol.species); Object.defineProperty(P, Symbol.species, { get() {} }); Object.defineProperty(P, Symbol.species, first) }", 4 },
        { "Object.freeze(P.prototype)", 4 },
        { "Object.getPrototypeOf(P.prototype).then = undefined; delete Object.getPrototypeOf(P.prototype).then", 4 },
    };
    for (size_t i = 0; i < countof(writes); i++) {
        JSContext *other = JS_NewContext(rt);
        CHECK(other);
        give_a_promise_of("P", other);
        js(writes[i].text);
        js("globalThis.at = 0; { let n = 0; (async () => { for (; n < 9; n++) await 0 })(); P.resolve().finally(() => {}).then(() => { at = n }) }");
        jobs();
        CHECK(js("at") == lk_own(ctx, js_int32(writes[i].jobs)));
        js("delete globalThis.P; delete globalThis.at");
        JS_FreeContext(other);
    }
}

static void a_generator_awaits_what_return_brings_to_its_delegate(void)
{
    js("(() => {\n"
       "globalThis.log = [];\n"
       "const say = x => { log.push(x) }, both = (n, p) => p.then(v => say(n + v.value + v.done), e => say(n + '!' + (e.name ?? e)));\n"
       "const run = (n, inner, how) => { const it = (async function* () { try { yield* inner } finally { say(n + 'z') } })(); it.next().then(() => { both(n, how(it)); both(n + '-', it.next()) }) };\n"
       "const ends = { [Symbol.asyncIterator]() { return { next: async () => ({ value: 1 }), return: async v => ({ value: v, done: true }), throw: async v => ({ value: 't' + v, done: true }) } } };\n"
       "(async () => { for (let i = 1; i < 10; i++) { await 0; say(i) } })();\n"
       "run('a', [1, 2], it => it.return(5)); run('b', ends, it => it.return(Promise.resolve(6))); run('c', ends, it => it.return(Promise.reject('r'))); run('d', [1], it => it.return(Promise.reject('r')));\n"
       "both('e', (async function* () {})().return(Object.defineProperty(Promise.resolve(1), 'constructor', { get() { throw 'p' } })));\n"
       "})()");
    jobs();
    CHECK(holds("log.join(' ') === '1 e!p 2 3 4 bz cz 5 az b6true b-undefinedtrue cundefinedtrue c-undefinedtrue dz 6 a5true a-undefinedtrue d!TypeError d-undefinedtrue 7 8 9'"));
    js("delete globalThis.log");
}

static JSValue stops(JSContext *realm, JSValueConst self, int argc, JSValueConst *argv)
{
    JS_ThrowInternalError(realm, "stopped");
    JS_SetUncatchableError(realm, realm->rt->current_exception);
    return JS_EXCEPTION;
}

/// `return()` of a generator inside of `yield *` asks a promise for its constructor, which can call the generator again: such a call waits.
/// The order is that of the stock Bun.
static void a_delegate_is_not_entered_twice(void)
{
    js("(() => {\n"
       "globalThis.log = [];\n"
       "const inner = { [Symbol.asyncIterator]() { return this }, next() { return { value: 1 } }, return(v) { log.push('return' + v); return { value: v, done: true } } };\n"
       "const it = (async function* () { yield* inner })(), value = Promise.resolve(5);\n"
       "let asked = 0;\n"
       "Object.defineProperty(value, 'constructor', { get() { log.push('asked'); if (asked++ < 3) it.next().then(r => log.push('next' + r.value + r.done)); return Promise } });\n"
       "it.next().then(() => it.return(value)).then(r => log.push('returned' + r.value + r.done), e => log.push(e.name));\n"
       "})()");
    jobs();
    CHECK(holds("log.join(' ') === 'asked return5 nextundefinedtrue returned5true'"));
    js("delete globalThis.log");
}

/// Once a stop has gone by, a generator that it hit answers again.
static void a_stopped_return_does_not_block_a_generator(void)
{
    give("stop", lk_own(ctx, JS_NewCFunction(ctx, stops, "stop", 0)));
    js("globalThis.log = []; globalThis.it = (async function* () {})(); it.next(); undefined");
    jobs();
    static const char hit[] = "{ let asked = 0; it.return(Object.defineProperty(Promise.resolve(1), 'constructor', { get() { return asked++ ? Promise : stop() } })) }";
    JSValue result = JS_Eval(ctx, hit, strlen(hit), "stop.js", JS_EVAL_TYPE_GLOBAL);
    CHECK(JS_IsException(result) && JS_IsUncatchableError(rt->current_exception));
    JS_FreeValue(ctx, JS_GetException(ctx));
    js("it.next().then(r => log.push(r.done)); undefined");
    jobs();
    CHECK(holds("log.join() === 'true'"));
    js("delete globalThis.log; delete globalThis.it; delete globalThis.stop");
}

/// A stop on its way out runs no `return()` of an iterator.
static void a_stop_closes_no_iterator(void)
{
    give("stop", lk_own(ctx, JS_NewCFunction(ctx, stops, "stop", 0)));
    js("globalThis.closed = 0; globalThis.endless = { [Symbol.iterator]() { return this }, next() { return { value: 1 } }, return() { closed++; return {} } };"
       "globalThis.Stops = class extends Promise { static resolve() { return stop() } }; undefined");
    static const char *const ways[] = { "Stops.all(endless)", "Stops.race(endless)", "Array.from(endless, stop)" };
    for (size_t i = 0; i < countof(ways); i++) {
        JSValue result = JS_Eval(ctx, ways[i], strlen(ways[i]), "stop.js", JS_EVAL_TYPE_GLOBAL);
        CHECK(JS_IsException(result) && JS_IsUncatchableError(rt->current_exception));
        JS_FreeValue(ctx, JS_GetException(ctx));
    }
    CHECK(holds("closed === 0"));
    js("delete globalThis.closed; delete globalThis.endless; delete globalThis.Stops; delete globalThis.stop");
}

/// A plain promise of a realm that nobody has changed is followed without a question. Later a promise that was given is asked once, and
/// again by its own `then()` when it names another constructor. The numbers are those of the stock Bun.
static void promise_all_asks_for_the_species_like_bun(void)
{
    js("globalThis.asked = 0; globalThis.first = Object.getOwnPropertyDescriptor(Promise, Symbol.species); globalThis.species = Promise;"
       "Object.defineProperty(Promise, Symbol.species, { configurable: true, get() { asked++; return species } });"
       "globalThis.ask = given => ['all', 'allSettled', 'any', 'race'].map(name => { asked = 0; Promise[name](given()).catch = 1; return asked }).join()");
    CHECK(holds("ask(() => [1, {}]) === '0,0,0,0'"));
    CHECK(holds("ask(() => [Promise.resolve(1)]) === '1,1,1,1'"));
    CHECK(holds("ask(() => [1, new Promise(() => {}), 2]) === '1,1,1,1'"));
    js("species = class Other extends Promise {}");
    CHECK(holds("ask(() => [1, {}]) === '0,0,0,0'"));
    CHECK(holds("ask(() => [Promise.resolve(1), 1]) === '2,2,2,2'"));
    jobs();
    js("Object.defineProperty(Promise, Symbol.species, first); delete globalThis.asked; delete globalThis.first; delete globalThis.species; delete globalThis.ask");
    ctx->std_promise_species = true;
}

/// A stop is thrown once. A promise that is rejected with it would keep it from whoever ends the jobs.
static void no_promise_takes_a_stop(void)
{
    static const char *const ways[] = {
        "Promise.resolve({ then: stop })",
        "Promise.resolve().then(() => ({ get then() { return stop() } }))",
        "Promise.resolve().then(() => new Promise(stop))",
        "Promise.resolve().then(() => Promise.try(stop))",
        "Promise.resolve().then(() => Promise.all({ [Symbol.iterator]: stop }))",
        "Promise.resolve().then(() => Promise.race({ [Symbol.iterator]: stop }))",
        "Promise.resolve().finally(stop)",
        "Promise.resolve().finally(() => ({ then: stop }))",
        "(async () => { await 0; stop() })()",
        "(async function* () { await 0; stop() })().next()",
        "Promise.resolve().then(() => (async function* () { stop() })().next())",
        "(async () => { await 0; for await (const x of { [Symbol.iterator]: () => ({ next: stop }) }); })()",
        "(async () => { await 0; for (const x of { [Symbol.iterator]: () => ({ next: () => ({ value: 1 }), return: stop }) }) throw 1 })()",
    };
    give("stop", lk_own(ctx, JS_NewCFunction(ctx, stops, "stop", 0)));
    for (size_t i = 0; i < countof(ways); i++) {
        JSContext *last;
        int result;
        js(ways[i]);
        do {
            result = JS_ExecutePendingJob(rt, &last);
        } while (result > 0);
        CHECK(result < 0 && JS_IsUncatchableError(rt->current_exception));
        JS_FreeValue(ctx, JS_GetException(ctx));
        jobs();
    }
    js("delete globalThis.stop");
}

static void instanceof_calls_no_function_of_the_engine(void)
{
    CHECK(holds("(() => { const target = new Proxy(function f() {}, { get(t, k) { if (k === 'prototype') throw new Error('p'); return t[k] } });"
                "  try { ({}) instanceof target } catch (error) { return error.message === 'p' && !error.stack.includes('hasInstance') } })()"));
    CHECK(holds("(() => { class Base {} class Last extends Base {} class Odd { static [Symbol.hasInstance](v) { return v === 7 } }"
                "  const bound = Base.bind(null), last = new Last();"
                "  return last instanceof Base && last instanceof bound && !({} instanceof Base) && !(1 instanceof Base) && 7 instanceof Odd && !(last instanceof Odd) })()"));
    CHECK(holds("[{}, 1, () => {}].every(right => { try { ({}) instanceof right } catch (error) { return error instanceof TypeError } })"));
    CHECK(holds("(() => { const is = new Function('a, b', 'return a instanceof b'); for (let i = 0; i < 400; i++) is({}, class {});"
                "  const own = { [Symbol.hasInstance]: Function.prototype[Symbol.hasInstance] };"
                "  return [Object.create(Function.prototype), Object.create(function () {}), own, new Proxy(Object.create(Function.prototype), {})].every(right =>"
                "    [{}, 1].every(left => { try { is(left, right) } catch (error) { return error instanceof TypeError } return false })"
                "    && Function.prototype[Symbol.hasInstance].call(right, {}) === false) })()"));
}

/// How deep the chain may be is a matter of the build: an optimized one follows it in a loop, as the stock Bun does.
static void instanceof_follows_a_long_chain_of_bound_functions(void)
{
#ifndef FORCE_GC_AT_MALLOC
    static const char *const bare[] = { "", "Object.setPrototypeOf(bound, null);" };
    for (size_t i = 0; i < countof(bare); i++) {
        char text[600];
        snprintf(text, sizeof(text), "(() => { const { bind } = Function.prototype, target = function () {}, object = new target(); let bound = target;"
            "  for (let i = 0; i < 20000; i++) { bound = bind.call(bound, null); Object.defineProperty(bound, 'name', { value: '' }); %s }"
            "  try { return object instanceof bound } catch (error) { return error instanceof RangeError } })()", bare[i]);
        CHECK(holds(text));
    }
#endif
}

static void a_string_gives_its_characters_to_a_copy_of_properties(void)
{
    CHECK(holds("JSON.stringify({...'ab'}) === '{\"0\":\"a\",\"1\":\"b\"}' && Object.keys({...''}).length === 0"));
    CHECK(holds("Object.keys({...('ab' + 'c'.repeat(9000))}).length === 9002 && {...'\\u20ac'}[0] === '\\u20ac'"));
    CHECK(holds("(({0: a, length, ...rest}) => a + length + JSON.stringify(rest))('abc') === 'a3{\"1\":\"b\",\"2\":\"c\"}'"));
    CHECK(holds("Object.keys({...1, ...true, ...Symbol('s'), ...10n, ...null, ...undefined}).length === 0"));
    CHECK(holds("JSON.stringify(Object.assign({}, 'ab', 1, null)) === '{\"0\":\"a\",\"1\":\"b\"}'"));
}

static void a_copy_skips_a_name_that_is_gone(void)
{
    js("globalThis.source = () => ({ a: 1, get b() { delete this.c; this.d = 4; return 2 }, c: 3 });"
       "globalThis.text = JSON.stringify;");
    CHECK(holds("(() => { for (let i = 0; i < 100; i++)"
                "  if (text(Object.assign({}, source())) !== '{\"a\":1,\"b\":2}' || text({ ...source() }) !== '{\"a\":1,\"b\":2}') return false; return true })()"));
    CHECK(holds("(({ a, ...rest }) => text(rest) === '{\"b\":2}')(source())"));
    CHECK(holds("Object.keys(Object.assign({}, { get b() { Object.defineProperty(this, 'c', { enumerable: false }); return 2 }, c: 3 })).join() === 'b'"));
    CHECK(holds("Object.keys({ ...Object.defineProperty({ get b() { Object.defineProperty(this, 'c', { enumerable: true }); return 2 } }, 'c',"
                "  { value: 3, configurable: true }) }).join() === 'b,c'"));
    CHECK(holds("(() => { const s = { a: 1, b: 2 }; return Object.keys(Object.assign({ set a(v) { delete s.b } }, s)).join() === 'a' })()"));
    CHECK(holds("(() => { const a = [1, 2, 3]; Object.defineProperty(a, 0, { get() { a.length = 1; return 0 }, enumerable: true }); return text({ ...a }) === '{\"0\":0}' })()"));
    js("delete globalThis.source; delete globalThis.text");
}

/// A name of digits in a wide text is the number of an element like any other. Its narrow form is not written here: then the engine would know that one.
static void a_wide_number_comes_first(void)
{
    uint16_t digits[10] = { '3', '1', '2', '3', '4', '5', '6', '7', '8', '7' };
    JSValue wide = JS_NewStringUTF16(ctx, digits, countof(digits));
    CHECK(JS_VALUE_GET_STRING(wide)->is_wide_char);
    give("wide", lk_own(ctx, wide));
    CHECK(holds("Object.keys({ b: 1, [wide]: 2, a: 3 })[0] === wide && Object.values({ b: 1, [wide]: 2, a: 3 }).join() === '2,1,3' && Object.entries({ b: 1, [wide]: 2 })[0][1] === 2"));
    CHECK(holds("(() => { let heard; const t = Object.create({ set [wide](v) { heard = Object.keys(this).length; } }); Object.assign(t, { b: 1, [wide]: 2 }); return heard === 0 && t.b === 1; })()"));
    CHECK(holds("Object.keys({ ...{ b: 1, [wide]: 2 }, c: 3 })[0] === wide && Object.keys(Object.assign({}, { b: 1, [wide]: 2 }))[0] === wide"));
    js("delete globalThis.wide");
}

/// Beside the standard written out: own names in their order, each looked up again, then read.
static void keys_values_and_entries_are_those_of_the_usual_way(void)
{
    js("var listed = (o, kind) => { o = Object(o); const out = []; for (const k of Reflect.ownKeys(o)) { if (typeof k !== 'string') continue; const d = Reflect.getOwnPropertyDescriptor(o, k); if (d === undefined || !d.enumerable) continue; out.push(kind === 'keys' ? k : kind === 'values' ? o[k] : [k, o[k]]); } return out; };"
       "var say = f => { log = []; let r; try { r = JSON.stringify(f(), (k, v) => v === undefined ? 'undefined' : typeof v === 'function' ? 'f' : typeof v === 'symbol' ? 's' : v); } catch (e) { r = String(e); } return r + log; }, log = [];"
       "var same = make => ['keys', 'values', 'entries'].every(kind => { const a = say(() => Object[kind](make())), b = say(() => listed(make(), kind)); if (a === b) return true; throw new Error(kind + ' ' + make + ' ' + a + ' ' + b); }); undefined");
    static const char *const makes[] = {
        "() => ({})", "() => ({ a: 1, b: 'x', c: undefined, d: null, e: {} })", "() => ({ b: 1, 30: 2, 4: 3, a: 5, 21: 6, 100000: 7, '4294967294': 8, 0: 9 })", "() => Object.defineProperty({ a: 1, 5: 2, 3: 3 }, 4, { value: 9 })", "() => { const o = {}; for (let i = 40; i--;) { o[i * 7 % 41] = i; o['n' + i] = i; } delete o[3]; delete o.n5; return o; }",
        "() => ({ 9: 1, get b() { log.push('b'); return 2; }, 8: 3 })", "() => ({ '2xl': 1, sm: 2, 7: 3, '1.5': 4, [Symbol.iterator]: 5 })",
        "() => ({ b: 1, 2: 2, a: 3, 1: 4 })", "() => ({ b: 1, '01': 2, '-1': 3, '1.5': 4, '4294967294': 5, '4294967295': 6, '9x': 7 })", "() => ({ a: 1, [Symbol('s')]: 2, b: 3, [Symbol.iterator]: 4 })",
        "() => { const o = { a: 1, b: 2, c: 3 }; delete o.b; o.d = 4; delete o.a; o.a = 5; return o; }", "() => Object.defineProperty({ a: 1, c: 2 }, 'b', { value: 3 })", "() => Object.defineProperty({ a: 1 }, 'a', { enumerable: false })", "() => Object.freeze({ a: 1, b: 2 })", "() => Object.create({ inherited: 1 }, { own: { value: 2, enumerable: true } })", "() => Object.assign(Object.create(null), { a: 1 })",
        "() => ({ a: 1, get b() { log.push('b'); return 2; }, c: 3 })", "() => { const o = { a: 1, get b() { delete this.c; return 2; }, c: 3, d: 4 }; return o; }", "() => { const o = { get a() { this.z = 1; Object.defineProperty(this, 'c', { enumerable: false }); return 1; }, b: 2, c: 3 }; return o; }", "() => ({ a: 1, get b() { throw new Error('no'); } })",
        "() => new Proxy({ a: 1, b: 2 }, { ownKeys(t) { log.push('ownKeys'); return Reflect.ownKeys(t); }, getOwnPropertyDescriptor(t, k) { log.push('get ' + k); return Reflect.getOwnPropertyDescriptor(t, k); }, get(t, k) { log.push('read ' + k); return t[k]; } })",
        "() => new Uint8Array([1, 2, 3])", "() => Object.assign([1, , 3], { x: 4 })", "() => (function () { return arguments; })(1, 2, 3)", "() => Object.assign(new String('abc'), { x: 1 })", "() => 'abc'", "() => 12", "() => Object.assign(() => 1, { x: 1 })", "() => Object.assign(new Date(0), { x: 1 })", "() => Object.assign(new Error('e'), { x: 1 })", "() => Object.assign(/x/, { x: 1 })",
        "() => new (class { a = 1; #b = 2; static c = 3; get d() { return 4; } })", "() => new (class A { constructor() { this.x = 1; } })", "() => JSON.parse('{\"b\":1,\"a\":2,\"5\":3}')", "() => Object.fromEntries(Array.from({ length: 300 }, (_, i) => ['n' + i, i]))", "() => ({ '\\u20ac': 1, '\\u0661': 2, '': 3 })", "() => Object.prototype", "() => globalThis.Math",
    };
    for (size_t i = 0; i < countof(makes); i++) {
        give("make", js(makes[i]));
        CHECK(holds("same(make)"));
    }
    CHECK(holds("(() => { const o = { a: {}, b: [] }, v = Object.values(o), e = Object.entries(o), k = Object.keys(o); v.push(1); e[0].push(2); k.push('z'); k[0] = 'q';"
                " return v.length === 3 && v[0] === o.a && e[0].length === 3 && e[1][1] === o.b && k.length === 3 && Object.keys(o).join() === 'a,b' && Array.isArray(k) && Object.getPrototypeOf(e[0]) === Array.prototype; })()"));
    CHECK(holds("(() => { const k = Object.keys({}); k.push('a'); return k.length === 1 && Object.keys({}).length === 0; })()"));
#ifndef FORCE_GC_AT_MALLOC
    CHECK(holds("(() => { const o = {}; for (let i = 0; i < 100000; i++) o['name' + i] = i; const k = Object.keys(o), e = Object.entries(o); return k.length === 100000 && k[99999] === 'name99999' && e[70000][1] === 70000; })()"));
#endif
    js("delete globalThis.same; delete globalThis.say; delete globalThis.listed; delete globalThis.log; delete globalThis.make");
}

static bool lists_in_one_walk(const char *object, int kind)
{
    LkValue o = js(object);
    JSValue list = js_list_plain_object(ctx, JS_VALUE_GET_OBJ(lk_decode(o)), kind);
    bool taken = !JS_IsUninitialized(list);
    JS_FreeValue(ctx, list);
    return taken;
}

static void only_plain_objects_are_listed_in_one_walk(void)
{
    static const struct { const char *object; bool keys, values; } cases[] = {
        { "({ a: 1, b: 2 })", true, true }, { "({})", true, true }, { "({ a: 1, [Symbol()]: 2 })", true, true }, { "Object.freeze({ a: 1 })", true, true }, { "new (class { a = 1; #b = 2 })", true, true }, { "Object.create(null)", true, true },
        { "({ get a() { return 1; } })", true, false }, { "({ a: 1, 1: 2 })", true, true }, { "({ '01': 1 })", true, true }, { "Object.defineProperty({ a: 1 }, 'b', { get() {} })", true, false },
        { "[1, 2]", false, false }, { "new Proxy({}, {})", false, false }, { "new String('a')", false, false }, { "new Date", false, false }, { "(function () { return arguments; })(1)", false, false }, { "new Uint8Array(2)", false, false }, { "() => 1", false, false },
    };
    for (size_t i = 0; i < countof(cases); i++) {
        CHECK(lists_in_one_walk(cases[i].object, JS_ITERATOR_KIND_KEY) == cases[i].keys);
        CHECK(lists_in_one_walk(cases[i].object, JS_ITERATOR_KIND_VALUE) == cases[i].values);
        CHECK(lists_in_one_walk(cases[i].object, JS_ITERATOR_KIND_KEY_AND_VALUE) == cases[i].values);
    }
}

/// Every amount of memory from nothing to enough: the list or the error, and nothing is left over, which the end of the unit shows.
static void lists_of_names_without_memory(void)
{
    LkValue objects[] = { js("({ a: {}, b: 'text ' + Math.random(), c: 3, d: [], e: null })"), js("({ a: {}, 7: 'text ' + Math.random(), c: 3, 5: [], 6: null })") };
    for (int k = 0; k < 2; k++) for (int kind = JS_ITERATOR_KIND_KEY; kind <= JS_ITERATOR_KIND_KEY_AND_VALUE; kind++) {
        int failed = 0;
        for (size_t memory = 0; memory < 1600; memory += 8) {
            JS_SetMemoryLimit(rt, rt->malloc_state.malloc_size + memory);
            JSValue list = JS_GetOwnPropertyNames2(ctx, lk_decode(objects[k]), JS_GPN_ENUM_ONLY | JS_GPN_STRING_MASK, kind);
            JS_SetMemoryLimit(rt, 0);
            if (JS_IsException(list)) {
                failed++;
                JS_FreeValue(ctx, JS_GetException(ctx));
            } else {
                CHECK(JS_VALUE_GET_OBJ(list)->u.array.count == 5);
            }
            JS_FreeValue(ctx, list);
        }
        CHECK(failed > 2 && failed < 200);
    }
}

/// The same copies again and again, while what the first one has learned stops being true.
static void a_copy_takes_a_layout_whole(void)
{
    js("var spread = o => ({ ...o }), assign = o => Object.assign({}, o), show = o => JSON.stringify([Reflect.ownKeys(o).map(String), Reflect.ownKeys(o).map(k => { const d = Reflect.getOwnPropertyDescriptor(o, k); return [d.value ?? 'none', !!d.get, !!d.writable, d.enumerable, d.configurable]; }), Object.getPrototypeOf(o) === Object.prototype]);"
       "var config = () => ({ casing: 1, escape: 2, inline: 3, start: 4 }); undefined");
    CHECK(holds("(() => { for (let i = 0; i < 200; i++) { const c = config(); if (show(spread(c)) !== show(c) || show(assign(c)) !== show(c)) return false; } return true; })()"));
    CHECK(holds("(() => { const c = config(), a = spread(c), b = assign(c); a.casing = 9; b.extra = 1; delete a.start; return c.casing === 1 && !('extra' in c) && c.start === 4 && !('extra' in config()) && show(spread(c)) === show(c); })()"));
    CHECK(holds("(() => { let heard = 0; Object.defineProperty(Object.prototype, 'inline', { configurable: true, set(v) { heard += v; } }); const a = assign(config()), s = spread(config()); delete Object.prototype.inline;"
                " return heard === 3 && !Object.hasOwn(a, 'inline') && Object.keys(a).length === 3 && s.inline === 3 && Object.hasOwn(assign(config()), 'inline'); })()"));
    CHECK(holds("(() => { Object.defineProperty(Object.prototype, 'start', { configurable: true, value: 0, writable: false }); let said; try { assign(config()); } catch (e) { said = e instanceof TypeError; } const s = spread(config()); delete Object.prototype.start; return said && s.start === 4 && assign(config()).start === 4; })()"));
    CHECK(holds("(() => { const c = Object.freeze(config()); return !Object.isFrozen(spread(c)) && !Object.isFrozen(assign(c)) && show(spread(c)) === show(config()); })()"));
    CHECK(holds("(() => { const c = config(), t = Object.preventExtensions({}); let said; try { Object.assign(t, c); } catch (e) { said = e instanceof TypeError; } return said && Object.keys(t).length === 0; })()"));
    CHECK(holds("(() => { const parent = {}, t = () => Object.create(parent), source = Object.assign(t(), config()); for (let i = 0; i < 200; i++) Object.assign(t(), source); let heard = 0; Object.defineProperty(parent, 'escape', { set() { heard++; }, configurable: true }); const got = Object.assign(t(), source); return heard === 1 && !Object.hasOwn(got, 'escape') && Object.keys(got).length === 3; })()"));
    CHECK(holds("(() => { const c = config(); Object.assign(c, c); const p = {}; Object.assign(p, c); p.x = 1; return Object.keys(c).length === 4 && Object.keys(p).length === 5; })()"));
    CHECK(holds("(() => { let heard = 0; const fresh = () => ({ casing: 1, inline: 3, other: 4 }); Object.defineProperty(Object.prototype, 'inline', { configurable: true, set(v) { heard += v; } });"
                " for (let i = 0; i < 9; i++) spread(fresh()); const a = assign(fresh()); delete Object.prototype.inline; return heard === 3 && !Object.hasOwn(a, 'inline'); })()"));
    js("delete globalThis.spread; delete globalThis.assign; delete globalThis.show; delete globalThis.config");
}

static void a_definition_exchanges_a_value(void)
{
    CHECK(holds("var named = (o, x) => ({ ...o, inline: x }), again = x => ({ a: 1, a: x }); true"));
    CHECK(holds("(() => { const kept = [{}, 'text' + 1, 2.5, null]; for (let i = 0; i < 200; i++) { const v = kept[i % 4], r = named({ inline: {}, b: 'x' + i }, v); if (r.inline !== v || r.b !== 'x' + i || Object.keys(r).join() !== 'inline,b' || again(v).a !== v) return false; } return true; })()"));
    CHECK(holds("(() => { let heard = 0; const o = { get inline() { return 1; }, set inline(v) { heard++; } }, r = named(o, 5); return r.inline === 5 && !heard && Object.getOwnPropertyDescriptor(r, 'inline').writable; })()"));
    CHECK(holds("(() => { const r = named(Object.freeze({ inline: 1 }), 2); r.inline = 3; return r.inline === 3; })()"));
    CHECK(holds("(() => { class A { x = 1; } class B extends A { x = 2; constructor() { super(); } } const b = new B; return b.x === 2 && Object.keys(b).length === 1; })()"));
    CHECK(holds("(() => { class A { constructor() { return Object.freeze({ x: 1 }); } } class B extends A { x = 2; } try { new B; } catch (e) { return e instanceof TypeError; } })()"));
    CHECK(holds("(() => { class A { constructor() { return Object.defineProperty({}, 'x', { value: 1, writable: true, enumerable: false, configurable: true }); } } class B extends A { x = 2; } const d = Object.getOwnPropertyDescriptor(new B, 'x'); return d.value === 2 && d.enumerable; })()"));
    js("delete globalThis.named; delete globalThis.again");
}

static void a_write_below_a_namespace_is_refused(void)
{
    static const char text[] = "export let x = 1;";
    JSValue module = JS_Eval(ctx, text, strlen(text), "sealed", JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
    JSModuleDef *definition = JS_VALUE_GET_PTR(module);
    JSValue done = JS_EvalFunction(ctx, module);
    give("ns", lk_own(ctx, JS_GetModuleNamespace(ctx, definition)));
    JS_FreeValue(ctx, done);
    js("globalThis.refused = change => { try { change() } catch (e) { return e instanceof TypeError } return false };");
    CHECK(holds("['x', 'other', Symbol.iterator].every(key => refused(() => { 'use strict'; Object.create(ns)[key] = 5 })"
                "  && refused(() => { 'use strict'; Object.create(Object.create(ns))[key] = 5 }) && !Reflect.set(Object.create(ns), key, 5))"));
    CHECK(holds("!Reflect.set(ns, 'x', 5, {}) && !Reflect.set(ns, 'other', 5) && refused(() => Object.assign(Object.create(ns), { x: 1 }))"));
    CHECK(holds("(() => { const own = Object.create(ns, { y: { value: 1, writable: true } }); own.y = 2; const middle = Object.create(ns, { x: { value: 1, writable: true } });"
                "  const below = Object.create(middle); below.x = 3; return own.y === 2 && below.x === 3 })()"));
    CHECK(holds("(() => { const set = new Function('o, v', \"'use strict'; o.added = v\"), keyed = new Function('o, k, v', \"'use strict'; o[k] = v\"),"
                "  top = {}, middle = Object.create(top);"
                "  for (let i = 0; i < 400; i++) { set(Object.create(middle), i); keyed(Object.create(middle), 'added', i) }"
                "  Object.setPrototypeOf(top, ns);"
                "  for (let i = 0; i < 400; i++) if (!refused(() => set(Object.create(middle), i)) || !refused(() => keyed(Object.create(middle), 'added', i))) return false;"
                "  return true })()"));
    CHECK(holds("['0', 1, '4294967294'].every(key => { const below = Object.create(Object.create(ns)); below[key] = 5;"
                "  return below[key] === 5 && Reflect.set(Object.create(ns), key, 5) && !Reflect.set(ns, key, 5) && !Reflect.set(ns, key, 5, {})"
                "    && refused(() => { 'use strict'; ns[key] = 5 }) })"));
    CHECK(holds("['4294967295', '-1', '01', '1.5'].every(key => !Reflect.set(Object.create(ns), key, 5))"));
    CHECK(holds("Array.prototype.push.call(Object.setPrototypeOf([], ns), 1) === 1 && Object.keys(Object.assign(Object.create(ns), { 0: 1 })).join() === '0'"));
    js("delete globalThis.ns; delete globalThis.refused");
}

static void private_elements_go_on_an_object_that_takes_nothing_new(void)
{
    js("globalThis.Back = class { constructor(o) { return o } };"
       "globalThis.Adds = class extends Back { #a = 1; #m() { return 2 } static read(o) { return o.#a + o.#m() } static write(o) { return o.#a = 5 } };");
    CHECK(holds("(() => { for (let i = 0; i < 300; i++) for (const o of [Object.freeze({}), Object.preventExtensions({ y: 1 }), Object.seal([1]), Object.freeze(() => 1), {}]) {"
                "  new Adds(o); if (Adds.read(o) !== 3 || Adds.write(o) !== 5) return false; } return true })()"));
    CHECK(holds("(() => { const o = Object.freeze({}); new Adds(o); try { new Adds(o) } catch (e) { return e instanceof TypeError && Object.isFrozen(o) } })()"));
    CHECK(holds("(() => { const o = Object.freeze({}); class Field extends Back { y = 1 } try { new Field(o) } catch (e) { return e instanceof TypeError } })()"));
    js("delete globalThis.Back; delete globalThis.Adds");
}

static void a_sort_writes_back_what_it_has_read(void)
{
    js("globalThis.sorted = (array, change) => array.sort((x, y) => { change(array); return x - y });");
    CHECK(holds("String(sorted([3, 1, 2], a => a.length = 0)) === '1,2,3' && String(sorted([1, 2, 3], a => a.length = 0)) === '1,2,3'"));
    CHECK(holds("String(sorted([1, 2, 3], a => { if (a.length) a.pop() })) === '1,2,3' && String(sorted([1, 2, 3], a => { a[0] = 100; delete a[1] })) === '1,2,3'"));
    CHECK(holds("(a => Object.is(a[0], 0) && Object.is(a[1], -0))([0, -0].sort((x, y) => 0))"));
    CHECK(holds("(a => { a.sort((x, y) => { a[0] = -0; a[1] = 0; return 0 }); return Object.is(a[0], 0) && Object.is(a[1], -0) })([0, -0])"));
    CHECK(holds("(calls => { new Proxy([1, 2], { set(t, k, v) { calls.push(k); return Reflect.set(t, k, v) } }).sort(); return calls.join() === '0,1' })([])"));
    CHECK(holds("(() => { try { Object.freeze([1, 2]).sort() } catch (error) { return error instanceof TypeError } })()"));
    CHECK(holds("Object.freeze([1]).sort().length === 1 && Object.freeze([undefined]).sort().length === 1"));
    CHECK(holds("(() => { let reads = 0; Array.prototype.sort.call({ length: 1, get 0() { reads++; return 1 } }); return reads === 0 })()"));
    CHECK(holds("(() => { const a = [3, 1, 2], b = a.toSorted((x, y) => { a.length = 0; return x - y }); return String(b) === '1,2,3' && a.length === 0 })()"));
    js("delete globalThis.sorted");
}

static void a_sort_asks_like_bun(void)
{
    js("globalThis.asked = (array, answer) => { const calls = []; const sorted = array.sort((x, y) => { calls.push(x + ',' + y); return answer(x, y) }); return calls.join(' ') + ' > ' + sorted.join() };"
       "globalThis.long = (length, less) => { let state = 7, calls = 0, seen = 0; const values = Array.from({ length }, (_, i) => ({ key: (state = state * 16807 % 2147483647) % 50, i }));"
       "  values.sort((x, y) => { calls++; seen = Math.imul(seen, 31) + x.i * 1009 + y.i | 0; return less(x.key, y.key) }); return calls + ',' + seen + ',' + values.every((x, i) => !i || values[i - 1].key < x.key || values[i - 1].key === x.key && values[i - 1].i < x.i) };");
    CHECK(holds("asked([0, 1], () => 0) === '1,0 > 0,1' && asked([0, 1, 2], () => 0) === '1,0 2,1 > 0,1,2'"));
    CHECK(holds("asked([0, 1, 2], () => -1) === '1,0 2,0 2,1 > 2,1,0' && asked([0, 1, 2], () => 1) === '1,0 2,1 > 0,1,2'"));
    CHECK(holds("asked([0, 1, 2], () => false) === '1,0 2,0 2,1 > 2,1,0' && asked([0, 1, 2], () => true) === '1,0 2,1 > 0,1,2'"));
    CHECK(holds("[NaN, undefined, null, '', '1', {}].every(answer => asked([0, 1, 2], () => answer) === '1,0 2,1 > 0,1,2')"));
    CHECK(holds("asked(Int32Array.of(5, 3, 8, 1, 9, 2, 7), (x, y) => x - y) === '3,5 8,5 1,5 1,3 9,5 9,8 2,5 2,3 2,1 7,5 7,9 7,8 > 1,2,3,5,7,8,9'"));
    CHECK(holds("[{ k: 1, i: 0 }, { k: 0, i: 1 }, { k: 1, i: 2 }, { k: 0, i: 3 }].sort((x, y) => x.k < y.k ? -1 : 1).map(x => x.i).join() === '1,3,0,2'"));
    CHECK(holds("[3, 1, 2].sort((x, y) => x > y).join() === '1,2,3' && [3, 1, 2].toSorted((x, y) => x > y).join() === '1,2,3'"));
    CHECK(holds("long(300, (x, y) => x - y) === '2111,230212353,true' && long(300, (x, y) => x < y ? -1 : 1) === '2111,230212353,true'"));
    CHECK(holds("long(5000, (x, y) => x - y) === '46639,-853432025,true'"));
    CHECK(holds("(() => { const values = Array.from({ length: 500 }, (_, i) => ({ i: i * 7 % 500 })); let left = 1500; try { values.sort((x, y) => { if (!left--) throw 'enough'; return x.i - y.i }) } catch (error) {"
                "  return error === 'enough' && values.every((x, i) => x.i === i * 7 % 500) } })()"));
    CHECK(holds("(() => { try { [2, 1].sort(() => 1n) } catch (error) { return error instanceof TypeError } })()"));
    CHECK(holds("(calls => { [3, , undefined, 1, 2].map(k => k && { toString() { calls.push(k); return String(k) } }).sort(); return calls.join() === '3,1,2' })([])"));
    CHECK(holds("['b', 'a', undefined, 'c', , 'a'].sort().join() === 'a,a,b,c,,'"));
    js("delete globalThis.asked; delete globalThis.long");
}

static void a_typed_sort_compares_the_values_that_were_there(void)
{
    CHECK(holds("(a => { a.sort((x, y) => { a.fill(9); return x - y }); return String(a) === '1,2,3' })(new Int32Array([3, 1, 2]))"));
    CHECK(holds("(a => { a.sort((x, y) => { a.fill(0n); return x < y ? -1 : 1 }); return String(a) === '1,2,3' })(new BigInt64Array([3n, 1n, 2n]))"));
    CHECK(holds("(a => { a.sort((x, y) => { a.reverse(); return x - y }); return String(a) === '1,2,3' })(new Float64Array([3, 1, 2]))"));
    CHECK(holds("(() => { const a = new Int32Array(new ArrayBuffer(20, { maxByteLength: 40 })); a.set([5, 4, 3, 2, 1]);"
                "  a.sort((x, y) => { if (a.length === 5) a.buffer.resize(8); return x - y }); return String(a) === '1,2' })()"));
    CHECK(holds("(() => { const a = new Int32Array([3, 1, 2]), seen = new Set(); a.sort((x, y) => { seen.add(x).add(y); if (a.length) a.buffer.transfer(); return x - y });"
                "  return a.length === 0 && [...seen].sort().join() === '1,2,3' })()"));
    CHECK(holds("(a => { try { a.sort(() => { throw 1 }) } catch (error) { return error === 1 && String(a) === '3,1,2' } })(new Uint8Array([3, 1, 2]))"));
}

static void a_join_inside_itself_gives_an_empty_text(void)
{
    CHECK(holds("(() => { const a = [1]; a.push(a, 2); return a.join() === '1,,2' && String(a) === '1,,2' && a.toLocaleString() === '1,,2' && a.join('-') === '1--2'"
                "  && a.join() === '1,,2' })()"));
    CHECK(holds("(() => { const b = [], c = [b, 1]; b.push(c, 2); return b.join() === ',1,2' && c.join() === ',2,1' && b.toLocaleString() === ',1,2' })()"));
    CHECK(holds("(() => { const like = { length: 2, 0: 'x', join: Array.prototype.join, toString: Array.prototype.toString }; like[1] = like; return like.join() === 'x,' })()"));
    CHECK(holds("(() => { const o = [1, { toString: () => o.join('+') }], twice = [1]; return o.join() === '1,' && [twice, twice].join() === '1,1' })()"));
    CHECK(holds("(() => { const t = []; t.push(t, { toString() { throw 1 } }); try { t.join() } catch (e) { return e === 1 && [t.length, t[0] === t].join() === '2,true' } })()"));
    CHECK(holds("(() => { const t = [0]; t.push(t); let n = 0; const odd = [t, { toString() { if (!n++) throw 1; return 'y' } }];"
                "  try { odd.join() } catch (e) {} return odd.join() === '0,,y' })()"));
#ifndef FORCE_GC_AT_MALLOC
    CHECK(holds("(() => { let deep = [1]; for (let i = 0; i < 100000; i++) deep = [deep]; try { deep.join() } catch (e) { return e instanceof RangeError } })()"));
#endif
}

static void a_date_of_one_number_is_read_as_in_bun(void)
{
    js("globalThis.day = text => { const d = new Date(text); return Number.isNaN(d.getTime()) ? '-' : [d.getFullYear(), d.getMonth() + 1, d.getDate()].join('.') };");
    CHECK(holds("['-0', '+1', '.1', '000000000', '-00', '+000', 'abc -0'].map(day).join() === '2000.1.1,2001.1.1,2001.1.1,2000.1.1,2000.1.1,2000.1.1,2000.1.1'"));
    CHECK(holds("['001', '-012', '013', '031', '032', '-50', '+100', '-5', '..5', 'jan +1'].map(day).join()"
                "  === '2001.1.1,2001.12.1,-,-,2032.1.1,1950.1.1,100.1.1,2001.5.1,2001.5.1,2001.1.1'"));
    CHECK(holds("day('-000001') === '-1.1.1' && day('+000000') === '0.1.1' && day('-000000') === '-' && day('Jan 1 0001') === '1.1.1' && day('Jan 5 2000') === '2000.1.5'"));
    CHECK(holds("['5+', '5 -', '5 +', '-0+', '.1 +', 'Jan 5 +', '2024 -', '5-', '+5 .', 'Jan 5 .'].map(day).join() === '-,-,-,-,-,-,-,2001.5.1,2001.5.1,2001.1.5'"));
    js("delete globalThis.day");
}

static int stops_at_once(JSContext *context, void *opaque)
{
    return 1;
}

static void last_index_is_zero_after_a_stop(void)
{
    static const struct {
        const char *call;
        const char *after;
    } calls[] = {
        { "text.replace(rx, 'b')", "rx.lastIndex === 0" },
        { "text.replaceAll(rx, 'bb')", "rx.lastIndex === 0" },
        { "text.match(rx)", "rx.lastIndex === 0" },
        { "'aa'.replace(rx, () => { rx.lastIndex = 7; for (;;); })", "rx.lastIndex === 7" },
        { "rx.exec = function () { this.lastIndex = 42; for (;;); }; text.replace(rx, 'b')", "rx.lastIndex === 42" },
        { "text.match(rx)", "rx.lastIndex === 42" },
        { "rx = /a|(?:b+)+c/g; ('aa' + 'b'.repeat(40)).replace(rx, 'x')", "rx.lastIndex === 0" },
    };
    js("globalThis.rx = /a/g; globalThis.text = 'a'.repeat(3000);");
    for (size_t i = 0; i < countof(calls); i++) {
        JS_SetInterruptHandler(rt, stops_at_once, NULL);
        ctx->interrupt_counter = 100;
        JSValue done = JS_Eval(ctx, calls[i].call, strlen(calls[i].call), "stop.js", JS_EVAL_TYPE_GLOBAL);
        JS_SetInterruptHandler(rt, NULL, NULL);
        CHECK(JS_IsException(done));
        JSValue error = JS_GetException(ctx);
        CHECK(JS_IsUncatchableError(error));
        JS_FreeValue(ctx, error);
        CHECK(holds(calls[i].after));
    }
    js("rx = /a/g; undefined");
    CHECK(holds("(() => { rx.lastIndex = 7; try { text.replace(rx, () => { throw 1 }) } catch (e) { return e === 1 && rx.lastIndex === 0 } })()"));
    js("delete globalThis.rx; delete globalThis.text");
}

static void with_resolvers_names_its_properties_as_bun(void)
{
    CHECK(holds("Reflect.ownKeys(Promise.withResolvers()).join() === 'resolve,reject,promise'"));
    CHECK(holds("(() => { class Mine extends Promise {} const made = Promise.withResolvers.call(Mine); made.resolve(1);"
                "  return made.promise instanceof Mine && typeof made.reject === 'function' })()"));
}

static int polls, stop_at;

#if !defined(NDEBUG) && !defined(_WIN32)
typedef enum Deed { ANSWERS, WRITES_AND_STOPS, CALLS, WRITES, WRITES_ELEMENT, WRITES_MAP, REMOVES_FROM_MAP, PREVENTS_EXTENSIONS, COLLECTS, DETACHES } Deed;
/// What a deed is done to: a function that changes nothing, a list, a map with the key 1 and a buffer, made before the handler is set.
static JSValue deed_function, deed_list, deed_map, deed_buffer;

static int handler_with_a_deed(JSContext *asked, void *opaque)
{
    const Deed deed = *(const Deed *)opaque;
    if (deed == CALLS)
        JS_FreeValue(asked, JS_Call(asked, deed_function, JS_UNDEFINED, 0, NULL));
    if (deed == WRITES || deed == WRITES_AND_STOPS) {
        JSValue global = JS_GetGlobalObject(asked);
        JS_SetPropertyStr(asked, global, "deeds", js_int32(7));
        JS_FreeValue(asked, global);
    }
    if (deed == WRITES_ELEMENT)
        JS_SetPropertyUint32(asked, deed_list, 0, js_int32(7));
    const JSValue one = js_int32(1);
    JSValueConst pair[] = { one, one };
    if (deed == WRITES_MAP)
        JS_FreeValue(asked, js_map_set(asked, deed_map, 2, pair, 0));
    if (deed == REMOVES_FROM_MAP)
        JS_FreeValue(asked, js_map_delete(asked, deed_map, 1, pair, 0));
    if (deed == PREVENTS_EXTENSIONS)
        JS_PreventExtensions(asked, deed_list);
    if (deed == DETACHES)
        JS_DetachArrayBuffer(asked, deed_buffer);
    if (deed == COLLECTS)
        JS_RunGC(JS_GetRuntime(asked));
    return deed == WRITES_AND_STOPS;
}
#endif

/// Compiled loops keep what they know behind the question. So whoever answers it does nothing else, and a build with assertions stops at the one who does.
static void a_handler_only_answers(void)
{
#if !defined(NDEBUG) && !defined(_WIN32)
    deed_function = lk_dup(js("(() => 1)"));
    deed_list = lk_dup(js("[1, 2, 3]"));
    deed_map = lk_dup(js("new Map([[1, 2]])"));
    deed_buffer = lk_dup(js("new ArrayBuffer(8)"));
    for (Deed deed = ANSWERS; deed <= DETACHES; deed++) {
        fflush(stdout);
        const pid_t child = fork();
        if (child == 0) {
            dup2(open("/dev/null", O_WRONLY), STDERR_FILENO);
            JS_SetInterruptHandler(rt, handler_with_a_deed, &deed);
            ctx->interrupt_counter = 100;
            JS_FreeValue(ctx, lk_decode(js("var deeds = 0; for (let i = 0; i < 50000; i++) ;")));
            _exit(0);
        }
        int status = 0;
        CHECK(child > 0 && waitpid(child, &status, 0) == child);
        const bool is_allowed = deed == ANSWERS || deed == WRITES_AND_STOPS;
        CHECK(is_allowed ? WIFEXITED(status) && WEXITSTATUS(status) == 0 : WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT);
    }
    JS_FreeValue(ctx, deed_function);
    JS_FreeValue(ctx, deed_list);
    JS_FreeValue(ctx, deed_map);
    JS_FreeValue(ctx, deed_buffer);
#endif
}

static int count_polls(JSContext *realm, void *opaque)
{
    return ++polls == stop_at;
}

static bool replaces_plainly(const char *text, const char *expression, const char *by)
{
    JSValue result = js_regexp_replace_plain(ctx, lk_decode(js(text)), lk_decode(js(expression)), lk_decode(js(by)));
    bool taken = !JS_IsUninitialized(result);
    JS_FreeValue(ctx, result);
    return taken;
}

static void replace_leaves_out_only_what_nobody_sees(void)
{
    CHECK(holds("'warm'.replace(/x/g, 'y') === 'warm' && 'warm'.replace(/x/g, 'y') === 'warm'"));
    CHECK(replaces_plainly("'bench'", "/\"/g", "'\"\"'") && replaces_plainly("'a\"b'", "/\"/g", "'\"\"'") && replaces_plainly("'\u20ac'", "/a/gu", "''"));
    CHECK(!replaces_plainly("'bench'", "/b/", "'c'") && !replaces_plainly("'bench'", "/b/gy", "'c'") && !replaces_plainly("'bench'", "/b/g", "'$&'"));
    CHECK(!replaces_plainly("'bench'", "Object.freeze(/b/g)", "'c'") && !replaces_plainly("'bench'", "Object.assign(/b/g, { exec: null })", "'c'") && !replaces_plainly("'bench'", "new (class extends RegExp {})('b', 'g')", "'c'"));
    CHECK(holds("var rx = /\"/g; rx.lastIndex = 3; 'bench'.replace(rx, '') === 'bench' && rx.lastIndex === 0"));
    CHECK(holds("rx.lastIndex = 3; '\"a\"b'.replace(rx, '\"\"') === '\"\"a\"\"b' && rx.lastIndex === 0"));
    CHECK(holds("'abc'.replace(/x*/g, '-') === '-a-b-c-' && 'axxb'.replace(/x*/g, '-') === '-a--b-' && ''.replace(/x*/g, '-') === '-' && 'abc'.replace(/$/g, '!') === 'abc!'"));
    CHECK(holds("'\\ud83d\\ude00a'.replace(/x*/gu, '-') === '-\\ud83d\\ude00-a-' && '\\ud83d\\ude00a'.replace(/x*/g, '-') === '-\\ud83d-\\ude00-a-' && '\\ud83d\\ude00a'.replace(/x*/gv, '-') === '-\\ud83d\\ude00-a-'"));
    CHECK(holds("'\\u20ac,a,b'.replace(/,/g, ';') === '\\u20ac;a;b' && 'a,b'.replace(/,/g, '\\u20ac') === 'a\\u20acb' && '\\u015f\\u00e9'.replace(/\\u00e9/g, '') === '\\u015f'"));
    CHECK(holds("var called = 0; 'abc'.replace(/x/g, () => called++) === 'abc' && called === 0 && 'abc'.replace(/b/g, m => m + m) === 'abbc'"));
    CHECK(holds("'aXbX'.replace(/(x)|(b)/gi, '.') === 'a...' && RegExp.lastMatch === 'X' && RegExp.leftContext === 'aXb' && RegExp.$1 === 'X'"));
    CHECK(holds("/q/.exec('pqr'); 'abc'.replace(/x/g, '') === 'abc' && RegExp.lastMatch === 'q'"));
    CHECK(holds("'aab'.replace(/(?<=a)a|b/g, '') === 'a' && 'abab'.replace(/a(?=b)/g, 'c') === 'cbcb' && 'a.b.c'.replace(/\\./g, '') === 'abc'"));
    CHECK(holds("(() => { try { 'abc'.replace(Object.freeze(/x/g), '') } catch (error) { return error.name === 'TypeError' } })()"));
    CHECK(holds("(() => { const seen = []; const r = 'abc'.replace({ toString() { seen.push('search'); return 'b' }, [Symbol.replace]: undefined }, { toString() { seen.push('by'); return 'x' } }); return r === 'axc' && seen.join() === 'search,by' })()"));

    CHECK(holds("var method = RegExp.prototype.exec, used = method; RegExp.prototype.exec = function (text) { called++; return used.call(this, text) }; 'abab'.replace(/a/g, '') === 'bb' && called === 3"));
    CHECK(holds("RegExp.prototype.exec = used; 'abab'.replace(/a/g, '') === 'bb' && called === 3"));
    CHECK(replaces_plainly("'bench'", "/b/g", "'c'"));
    CHECK(!replaces_plainly("'bench'", "/x/g", "'1234567$'") && !replaces_plainly("'bench'", "/x/g", "'12345678$'") && !replaces_plainly("'bench'", "/x/g", "'$'") && !replaces_plainly("'bench'", "/x/g", "'\\u20ac$'"));
    CHECK(replaces_plainly("'bench'", "/x/g", "'12345678'") && replaces_plainly("'bench'", "/x/g", "'123456789'") && replaces_plainly("'bench'", "/x/g", "''"));
    CHECK(holds("/[a-]*(?:\\b|$)/.exec('a-a-;')[0] === 'a-a' && /[a-]*(?:$|\\b)/.exec('a-a-;')[0] === 'a-a' && /[a-]*(?:$|(?=-))/.exec('a-a-;')[0] === 'a-a'"));
    CHECK(holds("(() => { const pair = '\\u{1f600}', mixed = (pair + '\\u0436').repeat(20); return /.(?=x)/.exec(mixed + 'x')[0] === '\\u0436' && !/.(?=x)/.test(mixed) && /.(?=x)/u.exec(mixed + pair + 'x')[0] === pair"
                " && /.(?=x)/.exec(mixed + pair + 'x')[0] === '\\ude00' && /[^\\u0436](?=x)/u.exec(mixed + 'x') === null && mixed.match(/[\\u0430-\\u044f]/gu).length === 20 && mixed.replace(/./gu, 'a') === 'a'.repeat(40)"
                " && mixed.replace(/./g, 'a') === 'a'.repeat(60) && /.(?=x)/u.exec('\\ud83d'.repeat(9) + 'x')[0] === '\\ud83d' && (mixed + '\\u2028').match(/./gu).length === 40 && '\\u2028\\u2029\\u4e00'.search(/./) === 2; })()"));
    CHECK(holds("'aXbX'.replace(/X/g, '[$&]') === 'a[X]b[X]' && 'aXbX'.replace(/X/g, '123456789$&') === 'a123456789Xb123456789X'"));
    CHECK(holds("'X'.replace(/X/g, '') === '' && 'aX'.replace(/X/g, '-') === 'a-' && 'Xa'.replace(/X/g, '-') === '-a' && 'XX'.replace(/X/g, '--') === '----' && ''.replace(/X/g, '-') === ''"));
    CHECK(holds("'a\\xffb'.replace(/\\xff/g, '-') === 'a-b' && 'a\\0b'.replace(/\\0/g, '-') === 'a-b' && 'ab'.replace(/\\u0162/g, '-') === 'ab' && '\\u0162b'.replace(/b/g, '-') === '\\u0162-'"));
    CHECK(holds("(() => { const x = /X/y; x.lastIndex = 1; return x.test('aX') && !x.test('aX') && !/X/y.test('aX') && /X/y.exec('X').index === 0 })()"));
    CHECK(holds("(() => { const x = /X/g, found = []; for (let m; (m = x.exec('XaXX')); ) found.push(m.index, m.length, x.lastIndex); return found.join() === '0,1,1,2,1,3,3,1,4' && x.lastIndex === 0 })()"));
    CHECK(holds("(() => { const m = /X(?:(b)){0}/.exec('aXb'), n = /X/d.exec('aX'); return m.length === 2 && m[1] === undefined && m.index === 1 && n.indices[0].join() === '1,2' })()"));
    static const char *const getters[] = { "flags", "hasIndices", "global", "ignoreCase", "multiline", "dotAll", "unicode", "unicodeSets", "sticky" };
    for (size_t i = 0; i < countof(getters); i++) {
        give("getter", lk_own(ctx, JS_NewString(ctx, getters[i])));
        CHECK(holds("called = 0; var own = Object.getOwnPropertyDescriptor(RegExp.prototype, getter); Object.defineProperty(RegExp.prototype, getter, { configurable: true, get() { called++; return own.get.call(this) } });"
                    " 'abab'.replace(/a/g, '') === 'bb' && called === 1"));
        CHECK(holds("Object.defineProperty(RegExp.prototype, getter, own); 'abab'.replace(/a/g, '') === 'bb' && called === 1"));
    }
    CHECK(holds("used = RegExp.prototype[Symbol.replace]; RegExp.prototype[Symbol.replace] = () => 'mine'; 'abab'.replace(/a/g, '') === 'mine'"));
    CHECK(holds("RegExp.prototype[Symbol.replace] = used; 'abab'.replace(/a/g, '') === 'bb'"));
    CHECK(holds("Object.defineProperty(RegExp.prototype, 'exec', { configurable: true, get() { called++; return used2 } }); var used2 = /x/.constructor.prototype.test; called = 0; try { 'abab'.replace(/a/g, '') } catch {} called > 0"));
    js("delete RegExp.prototype.exec");
    CHECK(holds("called = 0; 'abab'.replace(/a/g, '') === 'bb'"));
    js("Object.defineProperty(RegExp.prototype, 'exec', { value: method, writable: true, enumerable: false, configurable: true })");
    ctx->regexp_looks = 0;
    CHECK(replaces_plainly("'bench'", "/b/g", "'c'") && ctx->regexp_looks == 1);
    js("delete globalThis.method");
    js("delete globalThis.rx; delete globalThis.used; delete globalThis.used2; delete globalThis.own; delete globalThis.getter; delete globalThis.called");
}

static int place_of(const char *expression, const char *text, bool from_start)
{
    LkValue rx = js(expression), string = js(text);
    return js_regexp_place(ctx, lk_decode(rx), lk_decode(string), from_start);
}

/// `test` and `search` without the list of the match, beside `exec` on an equal expression: the answer, `lastIndex`, and what `RegExp` remembers.
static void test_and_search_need_no_list(void)
{
    js("var same = (make, text, at) => {"
       "  const seen = () => [RegExp.lastMatch, RegExp.$1, RegExp.leftContext, RegExp.rightContext, RegExp.input].join('|');"
       "  const by_exec = (r, start) => { const before = r.lastIndex; if (start) r.lastIndex = 0; const m = r.exec(text); if (start) r.lastIndex = before; return [start ? m ? m.index : -1 : !!m, r.lastIndex, seen()].join(); };"
       "  const one = make(), two = make(), three = make(), four = make();"
       "  for (const r of [one, two, three, four]) r.lastIndex = at;"
       "  /q/.exec('q'); const a = [one.test(text), one.lastIndex, seen()].join(); /q/.exec('q'); const b = by_exec(two, false);"
       "  /q/.exec('q'); const c = [text.search(three), three.lastIndex, seen()].join(); /q/.exec('q'); const d = by_exec(four, true);"
       "  return a === b && c === d; }; undefined");
    CHECK(holds("['', 'g', 'y', 'gy', 'gu', 'd', 'gd', 'i', 'v', 'yv'].every(flags => ['b', '(a)|(b)', '(?<n>a)b', '^', '$', '', 'x', '(?=b)', '(?<=a)b', '\\u20ac', '[^ab]', '(a)(b)(c)(d)(e)(f)(g)?(h)?(i)?'].every(source =>"
                " ['', 'ab', 'aab', 'xxabcdefghi', 'a\\u20acb', '\\ud83d\\ude00b'.slice(1), 'ab'.repeat(900).slice(3)].every(text => [0, 1, 2, 5, 2000, -3, 2147483647].every(at => same(() => (0, eval)('/' + (source || '(?:)') + '/' + flags), text, at) && same(() => new RegExp(source, flags), text, at)))))"));
    CHECK(place_of("/b/", "'ab'", false) == 1 && place_of("/b/", "'ab'", true) == 1 && place_of("/c/", "'ab'", false) == REGEXP_NOWHERE);
    static const char *const asked[] = {
        "var r = /b/; r.lastIndex = 1.5; r", "var r = /b/; r.lastIndex = { valueOf() { return 0; } }; r", "Object.freeze(/b/)", "var r = /b/; r.exec = () => null; r", "var r = /b/; r.own = 1; r",
        "new (class extends RegExp {})('b')", "Object.setPrototypeOf(/b/, {})", "({ exec() { return {}; } })", "/(b)()()()()()()()/",
    };
    for (size_t i = 0; i < countof(asked); i++)
        CHECK(place_of(asked[i], "'ab'", false) == REGEXP_ASK && place_of(asked[i], "'ab'", true) == REGEXP_ASK);
    CHECK(place_of("/b/", "12", false) == REGEXP_ASK && place_of("/b/", "var rope = 'ab'.repeat(5000); rope += rope; rope", false) == REGEXP_ASK);
    CHECK(holds("var method = RegExp.prototype.exec, called = 0; RegExp.prototype.exec = function (s) { called++; return method.call(this, s); }; /b/.test('ab') && 'ab'.search(/b/) === 1 && called === 2"));
    CHECK(place_of("/b/", "'ab'", false) == REGEXP_ASK);
    CHECK(holds("Object.defineProperty(RegExp.prototype, 'exec', { configurable: true, get() { called++; return method; } }); /b/.test('ab') && called === 3"));
    CHECK(holds("delete RegExp.prototype.exec; /b/.test('ab')"));
    js("Object.defineProperty(RegExp.prototype, 'exec', { value: method, writable: true, enumerable: false, configurable: true })");
    CHECK(place_of("/b/", "'ab'", false) == 1);
    CHECK(holds("'a.b.c'.replaceAll(/\\./g, '-') === 'a-b-c' && 'abab'.replaceAll(/(a)/g, '') === 'bb' && RegExp.$1 === 'a'"));
    CHECK(holds("(() => { try { 'a'.replaceAll(/a/, 'b'); } catch (e) { return e instanceof TypeError; } })() && (() => { try { 'a'.replaceAll(/a/y, 'b'); } catch (e) { return e instanceof TypeError; } })()"));
    CHECK(holds("called = 0; var own = Object.getOwnPropertyDescriptor(RegExp.prototype, Symbol.match); Object.defineProperty(RegExp.prototype, Symbol.match, { configurable: true, get() { called++; return own.value; } });"
                " 'abab'.replaceAll(/a/g, '') === 'bb' && called === 1"));
    CHECK(holds("Object.defineProperty(RegExp.prototype, Symbol.match, { ...own, value: false }); 'abab'.replaceAll(/a/g, '') === 'bb' && 'abab'.replaceAll(/a/, '') === 'bab'"));
    js("Object.defineProperty(RegExp.prototype, Symbol.match, own); delete globalThis.method; delete globalThis.called; delete globalThis.own; delete globalThis.same; delete globalThis.r; delete globalThis.rope");
}

/// A stop reaches both, once, and leaves `lastIndex` as the usual way does.
static void test_and_search_can_be_stopped(void)
{
    LkValue text = js("'a'.repeat(22) + 'b'"), rx = js("/^(a|a)*$/");
    JSObject *p = JS_VALUE_GET_OBJ(lk_decode(rx));
    JS_SetInterruptHandler(rt, count_polls, NULL);
    for (int from_start = 0; from_start < 2; from_start++) {
        p->prop[0].u.value = js_int32(7);
        ctx->interrupt_counter = 1000000;
        stop_at = 3;
        polls = 0;
        CHECK(js_regexp_place(ctx, lk_decode(rx), lk_decode(text), from_start) == REGEXP_THROWN && polls == 3);
        CHECK(JS_VALUE_GET_INT(p->prop[0].u.value) == (from_start ? 0 : 7));
        JSValue error = JS_GetException(ctx);
        CHECK(JS_IsUncatchableError(error));
        JS_FreeValue(ctx, error);
    }
    JS_SetInterruptHandler(rt, NULL, NULL);
}

/// The usual way must not come after an expression has run: it would run twice, and a request to stop would be lost.
static void replace_runs_an_expression_once(void)
{
    LkValue text = js("'a'.repeat(22) + 'b'"), slow = js("/^(a|a)*$|b/g"), by = js("'c'");
    CHECK(js_regexp_is_untouched(ctx, JS_VALUE_GET_OBJ(lk_decode(slow))));
    JS_SetInterruptHandler(rt, count_polls, NULL);
    ctx->interrupt_counter = 1000000;
    stop_at = -1;
    polls = 0;
    JSValue found = js_regexp_exec(ctx, lk_decode(slow), 1, vc((JSValue[]){ lk_decode(text) }));
    int once = polls;
    JS_FreeValue(ctx, found);
    CHECK(JS_IsObject(found) && once > 10);
    JS_SetPropertyStr(ctx, lk_decode(slow), "lastIndex", js_int32(0));
    polls = 0;
    JSValue replaced = js_string_replace(ctx, lk_decode(text), 2, vc((JSValue[]){ lk_decode(slow), lk_decode(by) }), 0);
    CHECK(JS_IsString(replaced) && polls >= once && polls <= once + 2);
    JS_FreeValue(ctx, replaced);

    for (stop_at = 1; stop_at < once; stop_at += once / 5) {
        polls = 0;
        CHECK(JS_IsException(js_string_replace(ctx, lk_decode(text), 2, vc((JSValue[]){ lk_decode(slow), lk_decode(by) }), 0)));
        CHECK(polls == stop_at);
        JSValue error = JS_GetException(ctx);
        CHECK(JS_IsUncatchableError(error));
        JS_FreeValue(ctx, error);
    }
    JS_SetInterruptHandler(rt, NULL, NULL);
}

/// A stop is asked for between two matches, however short they are.
static void replace_can_be_stopped_between_matches(void)
{
    LkValue text = js("'a'.repeat(200000)"), by = js("'b'");
    static const char *const expressions[] = { "/a/g", "/x*/g", "/(?=a)/gu" };
    JS_SetInterruptHandler(rt, count_polls, NULL);
    for (size_t i = 0; i < countof(expressions); i++) {
        LkValue rx = js(expressions[i]);
        CHECK(js_regexp_is_untouched(ctx, JS_VALUE_GET_OBJ(lk_decode(rx))));
        for (stop_at = -1; stop_at < 4; stop_at += 3) {
            polls = 0;
            ctx->interrupt_counter = JS_INTERRUPT_COUNTER_INIT;
            JSValue replaced = js_string_replace(ctx, lk_decode(text), 2, vc((JSValue[]){ lk_decode(rx), lk_decode(by) }), 0);
            if (stop_at < 0) {
                CHECK(JS_IsString(replaced) && polls >= 19);
            } else {
                CHECK(JS_IsException(replaced) && polls == stop_at && ctx->legacy_start < 50000);
                JS_FreeValue(ctx, JS_GetException(ctx));
            }
            JS_FreeValue(ctx, replaced);
        }
    }
    JS_SetInterruptHandler(rt, NULL, NULL);
}

/// Without memory `replace` leaves behind what the usual way does: `lastIndex` is 0 and `RegExp` knows the last match. A
/// short result of a long text needs little memory.
static void replace_fails_as_the_usual_way(void)
{
    static const struct { const char *text, *expression, *by; size_t memory; int last_match; bool fails; } cases[] = {
        { "'a'.repeat(200000)", "/a/g", "'b'.repeat(500)", 3000000, 199999, true },
        { "'b'.padStart(200001, 'a')", "/b/g", "'c'", 100000, 200000, true },
        { "'a'.repeat(200000)", "/a/g", "''", 100000, 199999, false },
    };
    for (size_t i = 0; i < countof(cases); i++) {
        LkValue text = js(cases[i].text), rx = js(cases[i].expression), by = js(cases[i].by);
        JSObject *expression = JS_VALUE_GET_OBJ(lk_decode(rx));
        expression->prop[0].u.value = js_int32(7);
        CHECK(js_regexp_is_untouched(ctx, expression));
        JS_SetMemoryLimit(rt, rt->malloc_state.malloc_size + cases[i].memory);
        JSValue replaced = js_string_replace(ctx, lk_decode(text), 2, vc((JSValue[]){ lk_decode(rx), lk_decode(by) }), 0);
        JS_SetMemoryLimit(rt, 0);
        CHECK(JS_IsException(replaced) == cases[i].fails && ctx->legacy_start == cases[i].last_match);
        CHECK(JS_VALUE_GET_INT(expression->prop[0].u.value) == 0);
        if (cases[i].fails)
            JS_FreeValue(ctx, JS_GetException(ctx));
        else
            CHECK(JS_IsString(replaced) && JS_VALUE_GET_STRING(replaced)->len == 0);
        JS_FreeValue(ctx, replaced);
    }
}

static LkValue from(JSContext *realm, const char *source)
{
    return lk_own(ctx, JS_Eval(realm, source, strlen(source), "other.js", JS_EVAL_TYPE_GLOBAL));
}

/// A function of the engine that belongs to another realm notes its matches there.
static void replace_knows_the_realm_of_a_function(void)
{
    JSContext *other = lk_context_create(rt, (void *)0x1234567890ull);
    CHECK(replaces_plainly("'aXb'", "/X/g", "'-'"));
    give("There", from(other, "RegExp"));
    CHECK(holds("var mine = RegExp.prototype.exec; /first/.exec('first'); RegExp.prototype.exec = There.prototype.exec; 'aXb'.replace(/X/g, '-') === 'a-b' && RegExp.lastMatch === 'first' && There.lastMatch === 'X'"));
    CHECK(!replaces_plainly("'aXb'", "/X/g", "'-'"));
    CHECK(holds("RegExp.prototype.exec = mine; mine = RegExp.prototype[Symbol.replace]; RegExp.prototype[Symbol.replace] = There.prototype[Symbol.replace]; 'aXb'.replace(/X/g, '-') === 'a-b'"));
    CHECK(!replaces_plainly("'aXb'", "/X/g", "'-'"));
    CHECK(holds("RegExp.prototype[Symbol.replace] = mine; mine = Object.getOwnPropertyDescriptor(RegExp.prototype, 'flags'); Object.defineProperty(RegExp.prototype, 'flags', Object.getOwnPropertyDescriptor(There.prototype, 'flags')); 'aXb'.replace(/X/g, '-') === 'a-b'"));
    CHECK(!replaces_plainly("'aXb'", "/X/g", "'-'"));
    CHECK(holds("Object.defineProperty(RegExp.prototype, 'flags', mine); true"));
    CHECK(replaces_plainly("'aXb'", "/X/g", "'-'") && !replaces_plainly("'aXb'", "new There('X', 'g')", "'-'"));
    js("delete globalThis.mine; delete globalThis.There");
    lk_context_destroy(other);
}

static bool matches_alone(const char *expression, const char *text)
{
    LkValue rx = js(expression), string = js(text);
    JSValue list = js_regexp_match_plain(ctx, lk_decode(rx), lk_decode(string));
    bool taken = !JS_IsUninitialized(list);
    JS_FreeValue(ctx, list);
    return taken;
}

static bool splits_alone(const char *expression, const char *text, const char *limit)
{
    LkValue rx = js(expression), string = js(text), most = js(limit);
    JSValue list = js_regexp_split_plain(ctx, lk_decode(rx), lk_decode(string), lk_decode(most));
    bool taken = !JS_IsUninitialized(list);
    JS_FreeValue(ctx, list);
    return taken;
}

/// `match` with `g` and `split` beside the usual way, which a property on the expression asks for: the list, `lastIndex`, and what `RegExp` remembers.
static void match_and_split_find_what_the_usual_way_finds(void)
{
    js("var same = (source, flags, text, ...limit) => {"
       "  const seen = () => [RegExp.lastMatch, RegExp.$1, RegExp.$2, RegExp.lastParen, RegExp.leftContext, RegExp.rightContext, RegExp.input];"
       "  const run = (own, work) => { const rx = new RegExp(source, flags); if (own) rx.own = 1; rx.lastIndex = 3; /q/.exec('q'); const got = work(rx); return JSON.stringify([got, got && got.map(x => x === undefined), rx.lastIndex, seen()]); };"
       "  const both = work => run(false, work) === run(true, work);"
       "  const at_end = () => { new RegExp(source, flags); run(false, rx => text.split(rx, ...limit)); return text !== '' && RegExp.leftContext === text && RegExp.lastMatch === ''; };"
       "  const list = own => { const rx = new RegExp(source, flags); if (own) rx.own = 1; const got = text.split(rx, ...limit); return JSON.stringify([got, got.map(x => x === undefined), rx.lastIndex]); };"
       "  if (both(rx => text.match(rx)) && (at_end() ? list(false) === list(true) : both(rx => text.split(rx, ...limit)))) return true;"
       "  throw new Error([source, flags, JSON.stringify(text), limit].join(' ')); };"
       "var sources = [',', ',\\\\s*', '(,)|(;)', '(?:)', 'x*', '$', '^', '\\\\b', '(?=b)', '(?<=a)', '.', '[^]', '(a)|b', '(?<n>a)?', '(,)(x)?', 'a|', '\\ud83d', '(?<!,)$', '(?=(b))'];"
       "var texts = ['', 'a', ',', 'ab', 'a,b;c , d', ',a,', 'aabbab', 'x\\nab\\n', '\\u20ac,b,\\u20ac', '\\ud83d\\ude00a\\ud83d\\ude00', '\\ud83d\\ud83d\\ude00,\\ude00', 'one,two,'.repeat(300), ('..' + 'a,b\\u20ac'.repeat(400)).slice(3)]; undefined");
#ifdef FORCE_GC_AT_MALLOC
    js("sources = sources.filter((_, i) => i % 5 === 2); texts = texts.slice(3, 10); undefined");
#endif
    CHECK(holds("sources.every(source => ['', 'g', 'gi', 'gm', 'gs', 'gu', 'u', 'gv', 'd', 'gd', 'y', 'gy', 'gyu'].every(flags => texts.every(text => same(source, flags, text))))"));
    CHECK(holds("sources.every(source => ['', 'u'].every(flags => texts.slice(0, 11).every(text => [-1, 0, 1, 2, 3, 4, 2 ** 32, 2 ** 32 + 2, 1.5, '2', null, undefined, { valueOf: () => 2 }].every(limit => same(source, flags, text, limit)))))"));
    CHECK(holds("var rope = 'a,b'.repeat(3000); rope += rope; same(',', 'g', rope) && same('b', 'g', { toString: () => 'abab', match: String.prototype.match, split: String.prototype.split })"));
    js("delete globalThis.same; delete globalThis.sources; delete globalThis.texts; delete globalThis.rope");
}

/// `RegExp` remembers a match at the end of the text although it ends no piece. The answers are those of the stock Bun.
static void split_remembers_the_match_at_the_end(void)
{
    static const struct { const char *call, *last; } cases[] = {
        { "'ab'.split(/$/)", "|ab|" }, { "'ab'.split(/$/, 1)", "|ab|" }, { "'ab'.split(/$/, 0)", "q||" }, { "'ab'.split(/b|$/)", "b|a|" }, { "'aba'.split(/b|$/)", "|aba|" },
        { "'aba'.split(/b|$/, 1)", "b|a|a" }, { "'aba'.split(/b|$/, 2)", "|aba|" }, { "'ab'.split(/x*/)", "|a|b" }, { "'ab cd'.split(/\\b/)", "|ab cd|" }, { "'a,b'.split(/(,)|$/, 2)", ",|a|b" },
        { "'a,b'.split(/(,)|$/, 3)", "|a,b|" }, { "''.split(/$/)", "||" }, { "''.split(/x/)", "q||" }, { "'ab'.split(/^/)", "||ab" }, { "'ab'.split(/a|(?<=b)/)", "|ab|" },
    };
    for (size_t i = 0; i < countof(cases); i++) {
        give("last", lk_own(ctx, JS_NewString(ctx, cases[i].last)));
        js("/q/.exec('q')");
        js(cases[i].call);
        CHECK(holds("[RegExp.lastMatch, RegExp.leftContext, RegExp.rightContext].join('|') === last"));
    }
    js("delete globalThis.last");
}

/// Everything that a script could hear goes the usual way, and what is put back is plain again.
static void match_and_split_ask_when_somebody_listens(void)
{
    CHECK(holds("'a,b'.split(/,/).length === 2 && 'aa'.match(/a/g).length === 2"));
    CHECK(matches_alone("/b/g", "'ab'") && matches_alone("/b/gy", "'ab'") && splits_alone("/b/", "'ab'", "undefined") && splits_alone("/b/g", "'ab'", "3") && splits_alone("/b/", "''", "0"));
    CHECK(!matches_alone("/b/", "'ab'") && !splits_alone("/b/y", "'ab'", "undefined") && splits_alone("/b/", "'ab'", "1.5") && !splits_alone("/b/", "'ab'", "'1'") && !splits_alone("/b/", "'ab'", "({})"));
    CHECK(matches_alone("new RegExp('b', 'g')", "'ab'") && matches_alone("RegExp(/b/g)", "'ab'") && splits_alone("Reflect.construct(RegExp, ['b'])", "'ab'", "undefined") && !splits_alone("Reflect.construct(RegExp, ['b'], class extends RegExp {})", "'ab'", "undefined"));
    CHECK(holds("(() => { const made = Object.getOwnPropertyDescriptors(new RegExp('b', 'g')), born = Object.getOwnPropertyDescriptors(/b/g); return JSON.stringify(made) === JSON.stringify(born) && Object.getPrototypeOf(new RegExp('b')) === RegExp.prototype; })()"));
    static const char *const others[] = {
        "Object.freeze(/b/g)", "var r = /b/g; r.exec = () => null; r", "var r = /b/g; r.constructor = Array; r", "new (class extends RegExp {})('b', 'g')", "Object.setPrototypeOf(/b/g, {})", "/(b)()()()()()()()/g",
    };
    for (size_t i = 0; i < countof(others); i++)
        CHECK(!matches_alone(others[i], "'ab'") && !splits_alone(others[i], "'ab'", "undefined"));
    CHECK(!matches_alone("var r = /b/g; r.lastIndex = 1.5; r", "'ab'") && splits_alone("var r = /b/g; r.lastIndex = 1.5; r", "'ab'", "undefined"));
    js("var called = 0, keep; undefined");
    static const struct { const char *owner, *name; bool match; } heard[] = {
        { "RegExp.prototype", "'exec'", true }, { "RegExp.prototype", "'flags'", true }, { "RegExp.prototype", "'global'", true }, { "RegExp.prototype", "'sticky'", true }, { "RegExp.prototype", "'unicodeSets'", true },
        { "RegExp.prototype", "'constructor'", false }, { "RegExp.prototype", "Symbol.match", false }, { "RegExp", "Symbol.species", false },
    };
    for (size_t i = 0; i < countof(heard); i++) {
        ctx->regexp_looks = 0;
        give("owner", js(heard[i].owner));
        give("key", js(heard[i].name));
        js("keep = Object.getOwnPropertyDescriptor(owner, key); called = 0;"
           "Object.defineProperty(owner, key, { configurable: true, get() { called++; return keep.get ? keep.get.call(this) : keep.value; } }); undefined");
        CHECK(!splits_alone("/,/", "'a,b'", "undefined") && matches_alone("/,/g", "'a,b'") == !heard[i].match);
        CHECK(holds("called = 0; 'a,b'.split(/,/).join() === 'a,b' && called > 0"));
        js("Object.defineProperty(owner, key, keep); undefined");
        CHECK(splits_alone("/,/", "'a,b'", "undefined") && matches_alone("/,/g", "'a,b'"));
    }
    CHECK(holds("RegExp.prototype.constructor = Array; (() => { try { 'a,b'.split(/,/); } catch (error) { return error instanceof TypeError; } })()"));
    CHECK(!splits_alone("/,/", "'a,b'", "undefined"));
    js("RegExp.prototype.constructor = RegExp; undefined");
    ctx->regexp_looks = 0;
    CHECK(splits_alone("/,/", "'a,b'", "undefined"));
    CHECK(holds("var seen = []; 'a,b'.split(/,/, { valueOf() { seen.push(1); return 1; } }).length === 1 && seen.length === 1"));
    CHECK(holds("Object.defineProperty(Array.prototype, 1, { configurable: true, set() { called = -1; } }); called = 0; var got = 'aaa'.match(/a/g).length + 'a,b'.split(/,/).length; delete Array.prototype[1]; got === 5 && called === 0"));
    js("delete globalThis.called; delete globalThis.keep; delete globalThis.owner; delete globalThis.key; delete globalThis.r; delete globalThis.seen; delete globalThis.got");
}

/// Stopped or without memory at each place in turn: the error, nothing left over, and `lastIndex` as the usual way leaves it.
static bool in(JSContext *realm, const char *source);

static bool matches_once(const char *expression)
{
    return js_regexp_matches_once(ctx, lk_decode(js(expression)));
}

static bool replaces_first(const char *text, const char *expression, const char *by)
{
    JSValue result = js_regexp_replace_first(ctx, lk_decode(js(text)), lk_decode(js(expression)), lk_decode(js(by)));
    bool taken = !JS_IsUninitialized(result);
    JS_FreeValue(ctx, result);
    return taken;
}

/// Without `g`, `match` is `exec` and `replace` stops at the first match, and neither reads the flags when nobody listens. Beside the usual way, which a property on the
/// expression asks for: the answer, its `index`, `input`, `groups` and `indices`, `lastIndex`, and what `RegExp` remembers.
static void one_match_is_what_the_usual_way_finds(void)
{
    js("var same = (source, flags, text, at, work) => {"
       "  const seen = () => [RegExp.lastMatch, RegExp.$1, RegExp.$2, RegExp.lastParen, RegExp.leftContext, RegExp.rightContext, RegExp.input];"
       "  const all = o => o && typeof o === 'object' ? [Array.isArray(o), Object.getPrototypeOf(o) === null, Reflect.ownKeys(o).map(key => { const d = Object.getOwnPropertyDescriptor(o, key); return [key, d.writable, d.enumerable, d.configurable, all(d.value)]; })] : [typeof o, o];"
       "  const run = own => { const rx = new RegExp(source, flags); if (own) rx.own = 1; rx.lastIndex = at; /q/.exec('q'); let got; try { got = all(work(rx, text)); } catch (error) { got = [error.name, error.message]; } return JSON.stringify([got, rx.lastIndex, seen()]); };"
       "  if (run(false) === run(true)) return true;"
       "  throw new Error([source, flags, JSON.stringify(text), at, work, run(false), run(true)].join(' ')); };"
       "var sources = [',', '(,)|(;)', '(?:)', 'x*', '$', '^', '\\\\b', '(?=b)', '(?<=a)', '[^]', '(a)|b', '(?<n>a)?(?<m>b)?', '(?:(?<n>a)|(?<n>b))', '\\ud83d', '(?=(b))', '(a)?(b)?(,)?()()()()()()()', '^/user/([^\\\\/]+)$'];"
       "var texts = ['', 'a', ',', 'a,b;c , d', 'aabbab', 'x\\nab\\n', '\\u20ac,b,\\u20ac', '\\ud83d\\ude00a', '/user/42', ('..' + 'a,b\\u20ac'.repeat(40)).slice(3)];"
       "var works = [(rx, text) => text.match(rx), (rx, text) => rx.exec(text), (rx, text) => text.replace(rx, '<>'), (rx, text) => text.replace(rx, ''), (rx, text) => text.replace(rx, '\\u015f'), (rx, text) => text.replace(rx, '[$&$1$<n>]'),"
       "  (rx, text) => text.replace(rx, (...all) => JSON.stringify(all)), (rx, text) => text.replaceAll(rx, '-'), (rx, text) => [...text.matchAll(rx)].join(), (rx, text) => rx.flags + rx, (rx, text) => rx[Symbol.match](text), (rx, text) => rx[Symbol.replace](text, '<>')]; undefined");
#ifdef FORCE_GC_AT_MALLOC
    js("sources = sources.filter((_, i) => i % 5 === 1); texts = texts.slice(3, 7); undefined");
#endif
    CHECK(holds("var turn = 0; sources.every(source => texts.every(text => works.every(work => same(source, ['', 'i', 'd', 'u', 'dv', 'ms', 'y', '', 'dy', 'g', 'dgimsuy'][turn++ % 11], text, turn % 3, work))))"));
    CHECK(holds("[-1, 1.5, NaN, '1', null, undefined, 2 ** 33].every(at => works.every(work => ['', 'y'].every(flags => same('b', flags, 'abb', at, work))))"));
    CHECK(holds("var rope = 'a,b'.repeat(3000); rope += rope; works.slice(0, 6).every(work => same('(b),', '', rope, 0, work))"));
    CHECK(holds("var letters = [...'dgimsuvy'], count = 0; for (let bits = 0; bits < 256; bits++) { const flags = letters.filter((_, i) => bits >> i & 1).join(''); if (/u.*v/.test(flags)) continue;"
                " const rx = new RegExp('a', flags), other = new RegExp('a', [...flags].reverse().join('')); other.own = 1; if (rx.flags !== flags || other.flags !== flags || String(rx) !== '/a/' + flags) throw new Error(flags); count++; } count === 192"));
    js("delete globalThis.same; delete globalThis.sources; delete globalThis.texts; delete globalThis.works; delete globalThis.rope; delete globalThis.letters; delete globalThis.count; delete globalThis.turn");
}

/// The list of a match is made in one piece: it has room for its groups and for nothing else.
static void the_list_of_a_match_is_made_at_once(void)
{
    static const struct { const char *source; uint32_t count; } cases[] = {
        { "/b/.exec('abc')", 1 }, { "'abc'.match(/(b)/)", 2 }, { "/(a)?(x)?(b)()()()()()()()/.exec('abc')", 11 }, { "'ab'.match(/(?<n>a)(?<m>b)/d)", 3 }, { "'/r/1'.match(/^(?:\\/a\\/([^/]+)|\\/r\\/([^/]+))$/)", 3 },
    };
    for (size_t i = 0; i < countof(cases); i++) {
        JSObject *list = JS_VALUE_GET_OBJ(lk_decode(js(cases[i].source)));
        CHECK(list->fast_array && list->u.array.count == cases[i].count && list->u.array.u1.size == cases[i].count);
        CHECK(JS_VALUE_GET_INT(list->prop[0].u.value) == cases[i].count);
    }
    CHECK(holds("(() => { const m = 'ab'.match(/(a)(x)?/); m.push(1); m.length = 6; m[8] = 2; return JSON.stringify(m) === '[\"a\",\"a\",null,1,null,null,null,null,2]' && 1 in m && 2 in m && !(4 in m); })()"));
}

static void one_match_asks_when_somebody_listens(void)
{
    CHECK(holds("'ab'.match(/b/).index === 1 && 'ab'.replace(/b/, 'c') === 'ac' && 'ab'.match(/b/).index === 1"));
    CHECK(matches_once("/b/") && matches_once("/b/y") && matches_once("/(?<n>b)/dv") && matches_once("new RegExp('b')") && !matches_once("/b/g") && !matches_once("/b/gy"));
    CHECK(replaces_first("'ab'", "/b/", "'c'") && replaces_first("'ab'", "/x/ims", "''") && !replaces_first("'ab'", "/b/g", "'c'") && !replaces_first("'ab'", "/b/y", "'c'") && !replaces_first("'ab'", "/b/", "'$&'"));
    static const char *const others[] = {
        "Object.freeze(/b/)", "var r = /b/; r.exec = () => null; r", "Object.defineProperty(/b/, 'flags', { value: '' })", "new (class extends RegExp {})('b')", "Object.setPrototypeOf(/b/, {})", "Object.setPrototypeOf(/b/, null)", "({})", "RegExp.prototype",
        "var r = /b/; r.lastIndex = 1.5; r", "var r = /b/; r.lastIndex = { valueOf() { throw 1; } }; r", "new Proxy(/b/, {})",
    };
    for (size_t i = 0; i < countof(others); i++) {
        CHECK(!matches_once(others[i]));
        if (JS_VALUE_GET_OBJ(lk_decode(js(others[i])))->class_id == JS_CLASS_REGEXP)
            CHECK(!replaces_first("'ab'", others[i], "'c'"));
    }
    js("var log = [], keep; undefined");
    static const struct { const char *name, *match, *replace, *flags; bool is_method; } heard[] = {
        { "'exec'", "exec", "exec", "", true }, { "'flags'", "flags", "flags", "flags" }, { "'hasIndices'", "hasIndices", "hasIndices", "hasIndices" }, { "'global'", "global", "global", "global" }, { "'ignoreCase'", "ignoreCase", "ignoreCase", "ignoreCase" },
        { "'multiline'", "multiline", "multiline", "multiline" }, { "'dotAll'", "dotAll", "dotAll", "dotAll" }, { "'unicode'", "unicode", "unicode", "unicode" }, { "'unicodeSets'", "unicodeSets", "unicodeSets", "unicodeSets" },
        { "'sticky'", "sticky", "sticky", "sticky" }, { "Symbol.match", "Symbol(Symbol.match)", "", "", true }, { "Symbol.replace", "", "Symbol(Symbol.replace)", "", true },
    };
    for (size_t i = 0; i < countof(heard); i++) {
        ctx->regexp_looks = 0;
        give("key", js(heard[i].name));
        give("called", lk_own(ctx, JS_NewString(ctx, heard[i].match)));
        js("keep = Object.getOwnPropertyDescriptor(RegExp.prototype, key);"
           "Object.defineProperty(RegExp.prototype, key, { configurable: true, get() { log.push(String(key)); return keep.get ? keep.get.call(this) : keep.value; } }); undefined");
        CHECK(holds("log = []; 'ab'.match(/(b)/)[1] === 'b' && log.join() === called"));
        give("called", lk_own(ctx, JS_NewString(ctx, heard[i].replace)));
        CHECK(holds("log = []; 'ab'.replace(/b/, 'c') === 'ac' && log.join() === called"));
        give("called", lk_own(ctx, JS_NewString(ctx, heard[i].flags)));
        CHECK(holds("log = []; /b/dm.flags === 'dm' && log.join() === called"));
        js("Object.defineProperty(RegExp.prototype, key, keep); undefined");
        if (!heard[i].is_method) {
            js("Object.defineProperty(RegExp.prototype, key, { get() { return key === 'flags' ? 'g' : true; } }); undefined");
            CHECK(!matches_once("/b/") && !replaces_first("'ab'", "/b/", "'c'"));
            js("Object.defineProperty(RegExp.prototype, key, keep); undefined");
        }
        ctx->regexp_looks = 0;
        CHECK(matches_once("/b/") && replaces_first("'ab'", "/b/", "'c'"));
    }
    CHECK(holds("keep = RegExp.prototype.exec; RegExp.prototype.exec = function (text) { log = [text, this.lastIndex]; return { index: 0, mine: true }; }; 'ab'.match(/b/).mine && log.join() === 'ab,0'"));
    CHECK(holds("RegExp.prototype.exec = () => 1; (() => { try { 'ab'.match(/b/); } catch (error) { return error instanceof TypeError; } })()"));
    CHECK(holds("RegExp.prototype.exec = keep; 'ab'.match(/b/)[0] === 'b'"));
    CHECK(holds("(() => { const seen = [], rx = /b/; rx.lastIndex = { valueOf() { seen.push(rx.global); return 7; } }; return 'ab'.match(rx).index === 1 && 'ab'.replace(rx, 'c') === 'ac' && seen.length === 2 && typeof rx.lastIndex === 'object'; })()"));
    CHECK(holds("Object.defineProperty(Array.prototype, 1, { configurable: true, set() { log = 'heard'; } }); log = ''; var got = 'ab'.match(/(a)(b)/); delete Array.prototype[1]; got[1] === 'a' && log === ''"));
    CHECK(holds("(() => { try { 'ab'.replaceAll(/b/, 'c'); } catch (error) { return error instanceof TypeError; } })()"));
    JSContext *other = JS_NewContext(rt);
    CHECK(in(other, "globalThis.there = /b/; 'ab'.match(there)[0] === 'b' && 'ab'.replace(there, 'c') === 'ac'"));
    JSValue global = JS_GetGlobalObject(other), there = JS_GetPropertyStr(other, global, "there");
    CHECK(!js_regexp_matches_once(ctx, there) && js_regexp_matches_once(other, there));
    give("there", lk_peek(there));
    CHECK(holds("Object.getPrototypeOf('ab'.match(there)) !== Array.prototype && 'ab'.replace(there, 'c') === 'ac' && there.flags === ''"));
    js("delete globalThis.there; delete globalThis.log; delete globalThis.keep; delete globalThis.key; delete globalThis.called; delete globalThis.r; delete globalThis.got");
    JS_FreeValue(other, there);
    JS_FreeValue(other, global);
    JS_FreeContext(other);
}

/// The room for the result is asked for at once, so its length has to be looked at before. The text here only says that it is that long: `/^/` matches without reading it.
static void a_first_match_is_not_replaced_beyond_the_longest_text(void)
{
    LkValue text = js("'x'.repeat(100)"), by = js("'y'"), rx = js("/^/");
    CHECK(replaces_first("'ab'", "/^/", "'y'"));
    JSString *string = JS_VALUE_GET_STRING(lk_decode(text));
    uint32_t length = string->len;
    string->len = JS_STRING_LEN_MAX;
    JSValue result = js_regexp_replace_first(ctx, lk_decode(text), lk_decode(rx), lk_decode(by));
    string->len = length;
    CHECK(JS_IsException(result) && threw("RangeError"));
    JS_FreeValue(ctx, result);
}

/// The layout of `RegExp.prototype` is looked at only so many times in a program. One that has been looked at does not count again, whatever was found: reading `flags`
/// many times before the first match, or with a getter of the program in the place of another, leaves the short ways to those who come later.
static void a_layout_is_looked_at_once(void)
{
    static const struct { const char *before, *each, *after; } cases[] = {
        { "globalThis.r = /a/gi; r.flags === 'gi'", "r.flags === 'gi'", "'aa'.match(/a/g).length === 2" },
        { "globalThis.r = /a/gi; 'b'.replace(r, () => 'c') === 'b'", "'b'.replace(r, () => 'c') === 'b' && r.flags === 'gi'", "'aa'.match(/a/g).length === 2" },
        { "globalThis.r = /a/; globalThis.own = Object.getOwnPropertyDescriptor(RegExp.prototype, 'sticky'); Object.defineProperty(RegExp.prototype, 'sticky', { value: true }); r.flags === 'y'", "r.flags === 'y' && 'a'.match(r).index === 0",
          "Object.defineProperty(RegExp.prototype, 'sticky', own); 'aa'.match(/a/g).length === 2" },
    };
    for (size_t i = 0; i < countof(cases); i++) {
        JSContext *other = JS_NewContext(rt);
        CHECK(in(other, cases[i].before));
        for (int again = 0; again < 40; again++)
            CHECK(in(other, cases[i].each));
        CHECK(other->regexp_looks < 8);
        CHECK(in(other, cases[i].after) && in(other, "'a'.match(/a/)[0] === 'a'"));
        JSValue rx = JS_Eval(other, "/a/", 3, "other.js", JS_EVAL_TYPE_GLOBAL);
        CHECK(js_regexp_matches_once(other, rx) && js_regexp_has_plain_flags(other, JS_VALUE_GET_OBJ(rx)));
        JS_FreeValue(other, rx);
        JS_FreeContext(other);
    }
}

static void match_and_split_can_be_ended_anywhere(void)
{
    LkValue text = js("'a,'.repeat(200000)"), rx = js("/,/g"), none = js("undefined");
    JSObject *p = JS_VALUE_GET_OBJ(lk_decode(rx));
    JS_SetInterruptHandler(rt, count_polls, NULL);
    for (int split = 0; split < 2; split++) {
        for (stop_at = 1; stop_at < 4; stop_at++) {
            polls = 0;
            p->prop[0].u.value = js_int32(7);
            ctx->interrupt_counter = JS_INTERRUPT_COUNTER_INIT;
            JSValue list = split ? js_regexp_split_plain(ctx, lk_decode(rx), lk_decode(text), lk_decode(none)) : js_regexp_match_plain(ctx, lk_decode(rx), lk_decode(text));
            CHECK(JS_IsException(list) && polls == stop_at && ctx->legacy_start < 150000);
            CHECK(JS_VALUE_GET_INT(p->prop[0].u.value) == (split ? 7 : 0));
            JS_FreeValue(ctx, JS_GetException(ctx));
        }
    }
    JS_SetInterruptHandler(rt, NULL, NULL);
    static const struct { const char *rx, *text; bool splits; uint32_t count, step; } cases[] = {
        { "/,/g", "'aa,bb,cc,dd,ee'", false, 4, 8 },
        { "/,/g", "'aa,bb,cc,dd,ee'", true, 5, 8 },
        { "/(,)(x)?/", "'aa,bb,xcc,dd,xee'", true, 13, 8 },
        { "/\\w+/g", "'ab,cd;'.repeat(20)", false, 40, 48 },
        { "/([,;])/u", "'\\u4e2db,\\ud83d\\ude00d;'.repeat(20)", true, 81, 48 },
    };
    for (int i = 0; i < countof(cases); i++) {
        LkValue one = js(cases[i].rx), of = js(cases[i].text);
        int failed = 0, made = 0;
        for (size_t memory = 0; memory < 128 * cases[i].step; memory += cases[i].step) {
            js_flush_block_caches(rt);
            JS_SetMemoryLimit(rt, rt->malloc_state.malloc_size + memory);
            JSValue list = cases[i].splits ? js_regexp_split_plain(ctx, lk_decode(one), lk_decode(of), lk_decode(none)) : js_regexp_match_plain(ctx, lk_decode(one), lk_decode(of));
            JS_SetMemoryLimit(rt, 0);
            CHECK(JS_IsException(list) || JS_IsObject(list));
            if (JS_IsException(list)) {
                failed++;
                JS_FreeValue(ctx, JS_GetException(ctx));
            } else {
                made++;
                CHECK(JS_VALUE_GET_OBJ(list)->u.array.count == cases[i].count);
            }
            JS_FreeValue(ctx, list);
        }
        CHECK(failed > 3 && made > 3);
    }
}

static bool in(JSContext *realm, const char *source)
{
    JSValue v = JS_Eval(realm, source, strlen(source), "other.js", JS_EVAL_TYPE_GLOBAL);
    bool yes = JS_VALUE_GET_TAG(v) == JS_TAG_BOOL && JS_VALUE_GET_BOOL(v);
    if (JS_IsException(v))
        JS_FreeValue(realm, JS_GetException(realm));
    JS_FreeValue(realm, v);
    return yes;
}

/// 0: something is asked the usual way. 1: matching is plain, but `replace` is not there yet or not the one of the engine. 2: both are plain.
static int how_plain(JSContext *realm)
{
    JSValue rx = JS_Eval(realm, "/a/g", 4, "other.js", JS_EVAL_TYPE_GLOBAL);
    int how = js_regexp_matches_plainly(realm, JS_VALUE_GET_OBJ(rx)) + js_regexp_is_untouched(realm, JS_VALUE_GET_OBJ(rx));
    JS_FreeValue(realm, rx);
    return how;
}

/// `exec` and `Symbol.replace` are made when somebody first asks for them, in any order. Each time the layout changes and the places are looked for anew.
static void matching_does_not_wait_for_replace(void)
{
    static const struct { const char *before; int how; const char *first; int then; const char *second; int last; } orders[] = {
        { "true", 0, "/a/.exec('a').length === 1", 1, "'aa'.replace(/a/g, 'b') === 'bb'", 2 },
        { "typeof RegExp.prototype[Symbol.replace] === 'function'", 0, "/a/.exec('a').length === 1", 2, "true", 2 },
        { "'aa'.replace(/a/g, 'b') === 'bb'", 2, "'aa'.match(/a/g).length === 2 && 'a,a'.split(/,/).length === 2 && /a/.test('a') && /a/.toString() === '/a/'", 2, "'aa'.search(/a/) === 0", 2 },
        { "/a/.exec('a').length === 1 && delete RegExp.prototype[Symbol.replace]", 1, "'aa/a/g'.replace(/a/g, 'b') === 'aab'", 1, "RegExp.prototype[Symbol.replace] = () => 'mine'; 'aa'.replace(/a/g, 'b') === 'mine'", 1 },
        { "'aa'.replace(/a/g, 'b') === 'bb'", 2, "var own = RegExp.prototype[Symbol.replace], n = 0; Object.defineProperty(RegExp.prototype, Symbol.replace, { get() { n++; return own }, configurable: true }); 'aa'.replace(/a/g, 'b') === 'bb' && n === 1", 1,
          "Object.defineProperty(RegExp.prototype, Symbol.replace, { value: own, writable: true, configurable: true }); 'aa'.replace(/a/g, 'b') === 'bb' && n === 1", 2 },
        { "'aa'.replace(/a/g, 'b') === 'bb'", 2, "var exec = RegExp.prototype.exec; RegExp.prototype.exec = function (text) { return exec.call(this, text) }; 'aa'.replace(/a/g, 'b') === 'bb'", 0,
          "RegExp.prototype.exec = exec; 'aa'.replace(/a/g, 'b') === 'bb'", 2 },
        { "'aa'.replace(/a/g, 'b') === 'bb'", 2, "RegExp.prototype[Symbol.replace] = RegExp.prototype[Symbol.split]; 'aa'.replace(/a/g, 1).length === 1", 1, "delete RegExp.prototype.exec", 0 },
    };
    for (size_t i = 0; i < countof(orders); i++) {
        JSContext *other = JS_NewContext(rt);
        CHECK(in(other, orders[i].before));
        CHECK(how_plain(other) == orders[i].how);
        CHECK(in(other, orders[i].first));
        CHECK(how_plain(other) == orders[i].then);
        CHECK(in(other, orders[i].second));
        CHECK(how_plain(other) == orders[i].last);
        CHECK(other->regexp_looks < 16);
        JS_FreeContext(other);
    }
}

/// The short ways for flat texts against the long ones, which a wrapped text and wrapped arguments take.
static void flat_texts_are_searched_as_all_others(void)
{
    js("globalThis.same = (text, name, ...args) => { const long = args.map(a => typeof a === 'number' || typeof a === 'string' ? { [Symbol.toPrimitive]: () => a } : a);"
       " const a = text[name](...args), b = String.prototype[name].apply(new String(text), long); if (Object.is(a, b)) return true; throw new Error([text, name, args, a, b].join('|')) };"
       "globalThis.places = [0, 1, 3, 4, 5, 12, 13, 99, -1, -5, -13, -99, 2147483647, -2147483648, 2.7, NaN, Infinity, -Infinity, '4', undefined, null, -0]; undefined");
    CHECK(holds("['name=a&page=3', 'name=\\u015f&page=3', '', '&'].every(t => places.every(p => ['&', '=', '', 'page', '3', 'x', '\\u015f', 'name=a&page=3 '].every(w =>"
                " ['indexOf', 'lastIndexOf', 'includes', 'startsWith', 'endsWith'].every(f => same(t, f, w, p) && same(t, f, w))) && same(t, 'slice', p) && places.every(q => same(t, 'slice', p, q))))"));
    CHECK(holds("'undefined'.indexOf() === 0 && 'undefined'.includes() && 'undefined'.slice() === 'undefined' && String.prototype.slice.call(12345, 1, 3) === '23'"));
    CHECK(holds("(() => { try { 'a'.startsWith(/a/) } catch (error) { return error.name === 'TypeError' } })() && (() => { try { ''.indexOf.call(null, 'a') } catch (error) { return error.name === 'TypeError' } })()"));
    CHECK(holds("(() => { let rope = 'x'.repeat(9000); rope += 'needle' + rope; return rope.indexOf('needle') === 9000 && rope.slice(9000, 9006) === 'needle' && rope.slice(1000, 15000).indexOf('needle', 10) === 8000 })()"));
    js("delete globalThis.same; delete globalThis.places");
}

static void one_text_is_joined_to_itself(void)
{
    CHECK(holds("['a'].join() === 'a' && ['a'].join('-') === 'a' && ['a'].join(undefined) === 'a' && [['b']].join() === 'b' && [null].join() === '' && [,].join() === '' && [].join('x') === '' && ['a', 'b'].join('') === 'ab'"));
    CHECK(holds("(() => { const long = ['a']; long.length = 3; return long.join('+') === 'a++' })() && (() => { const kept = ['a']; let s = kept.join(); s += 'b'; return kept[0] === 'a' && s === 'ab' })()"));
    CHECK(holds("(() => { let seen = 0; ['a'].join({ toString() { seen++; return '' } }); return seen === 1 })() && (() => { try { ['a'].join(Symbol()) } catch (error) { return error.name === 'TypeError' } })()"));
    CHECK(holds("(() => { const own = ['a']; Object.defineProperty(own, 0, { get: () => 'g' }); return own.join() === 'g' })() && Array.prototype.join.call({ 0: 'o', length: 1 }) === 'o' && ['a'].toLocaleString() === 'a'"));
}

static void a_few_digits_are_a_number(void)
{
    CHECK(holds("[['0', 0], ['7', 7], ['007', 7], ['25', 25], ['999999999', 999999999], ['1234567890', 1234567890], ['', 0], [' 5', 5], ['5 ', 5], ['-5', -5], ['+5', 5], ['-0', -0], ['1e3', 1000], ['0x10', 16], ['1.5', 1.5],"
                " ['1_0', NaN], ['5n', NaN], ['\\u0663', NaN], ['a', NaN], ['12a', NaN], ['\\u20ac', NaN]].every(([text, number]) => Object.is(Number(text), number) && Object.is(+text, number) && Object.is(text * 1, number * 1))"));
    CHECK(holds("(() => { let rope = '1'.repeat(9000); rope += '2'; return Number(rope) === Infinity && Number('12345'.slice(1, 3)) === 23 })()"));
}

/// Whoever takes the elements of an object that is like a list asks for its length as the standard says: nothing below zero, nothing that is no number, and what is too
/// long is too long. The third element of each list tells when somebody asks for more than there is.
static void a_length_below_zero_is_none(void)
{
    js("globalThis.like = (length, ...items) => Object.defineProperty(Object.assign({ length }, items), 2, { get() { throw 'third' } });"
        "globalThis.given = function () { return arguments.length };"
        "globalThis.lent = length => (function () { arguments.length = length; return Object.defineProperty(arguments, 2, { get() { throw 'third' }, configurable: true }) })('a', 'b');"
        "globalThis.failed = f => { try { return f() } catch (error) { return error } }; 0");
    CHECK(holds("[-1, -4294967295, -4294967294, -Infinity, NaN, -0.5, 0.9, '-1', 'x', null, undefined].every(n => given.apply(null, like(n, 1, 2)) === 0 && Reflect.apply(given, null, like(n, 1, 2)) === 0"
                " && Reflect.construct(Array, like(n, 1, 2)).length === 0 && given(...lent(n)) === 0 && [...lent(n)].length === 0 && Array.from(lent(n)).length === 0)"));
    CHECK(holds("[2, 2.9, '2', { valueOf() { return 2 } }].every(n => given.apply(null, like(n, 1, 2)) === 2 && [...lent(n)].join() === 'a,b' && Reflect.construct(Array, like(n, 5, 6)).join() === '5,6')"));
    CHECK(holds("[2 ** 32 - 1, 2 ** 32, 2 ** 32 + 2, 2 ** 53, Infinity].every(n => failed(() => given.apply(null, like(n, 1, 2))) instanceof RangeError && failed(() => Reflect.construct(Array, like(n, 1, 2))) instanceof RangeError"
                " && failed(() => [...lent(n)]) === 'third')"));
    CHECK(holds("(() => { let asked = 0; given.apply(null, { length: { valueOf() { asked++; return -1 } } }); return asked === 1 && failed(() => given.apply(null, { length: 1n })) instanceof TypeError })()"));
    CHECK(holds("Array.prototype.keys.call({ length: -1 }).next().done && Array.prototype.values.call({ length: 2 ** 32 + 2, 0: 7 }).next().value === 7"));
    CHECK(holds("Reflect.ownKeys(new Proxy({}, { ownKeys: () => like(-1, 'a', 'b') })).length === 0 && failed(() => Reflect.ownKeys(new Proxy({}, { ownKeys: () => like(2 ** 32 + 2, 'a', 'b') }))) === 'third'"));
    CHECK(holds("[-1, 2 ** 32].every((n, i) => { const x = /x/; x.exec = () => Object.assign(like(n, 'x', 'y'), { index: 1 }); const answer = failed(() => 'axb'.replace(x, '[$&]')); return i === 0 ? answer === 'a[x]b' : answer instanceof RangeError })"));
    CHECK(holds("(() => { const asked = [], x = /x/; x.exec = () => new Proxy({ length: 2 ** 32, 0: 'x', index: 1 }, { get: (found, key) => { asked.push(key); return found[key] } });"
                " return failed(() => 'axb'.replace(x, '')) instanceof RangeError && asked.join() === 'length,0,index' })()"));
    CHECK(holds("[-1, 2 ** 32].every((n, i) => { const list = new Proxy(['a', 'b'], { get: (list, key) => { if (key === '2') throw 'third'; return key === 'length' ? n : list[key] } }), seen = [];"
                " const last = failed(() => JSON.parse('{\"p\":0,\"q\":0}', function (key, value) { key === 'p' ? this.q = list : seen.push(key); return value }));"
                " return i === 0 ? seen.join() === 'q,' : seen.length === 0 && last instanceof RangeError })"));
    js("delete globalThis.like; delete globalThis.given; delete globalThis.lent; delete globalThis.failed; 0");
}

static void a_cut_array_with_holes_keeps_no_element(void)
{
    js("globalThis.holes = () => { const list = []; for (let i = 3; i < 12; i++) list[i] = i; return list };"
       "globalThis.cut = (list, length) => { list.length = length; return list.length + ':' + Object.keys(list).join() };");
    CHECK(holds("[0, 1, 4, 7, 11, 100].map(n => cut(holes(), n)).join(' ') === '0: 1: 4:3 7:3,4,5,6 11:3,4,5,6,7,8,9,10 100:3,4,5,6,7,8,9,10,11'"));
    CHECK(holds("(() => { const far = []; for (let i = 0; i < 2000; i += 3) far[i] = i; return cut(far, 5) === '5:0,3' && cut(far, 0) === '0:' })()"));
    CHECK(holds("(() => { const list = holes(); list.a = 1; list[1.5] = 2; list[-1] = 3; return cut(list, 2) === '2:a,1.5,-1' })()"));
    CHECK(holds("(() => { const list = holes(); Object.defineProperty(list, 6, { value: 6, configurable: false }); return cut(list, 1) === '7:3,4,5,6' })()"));
    CHECK(holds("(() => { 'use strict'; const list = holes(); Object.defineProperty(list, 6, { value: 6, configurable: false });"
                "  try { list.length = 1 } catch (e) { return e instanceof TypeError && list.length === 7 && Object.keys(list).join() === '3,4,5,6' } })()"));
    js("delete globalThis.holes; delete globalThis.cut");
}

/// `drop()` of an iterator lets go of what it goes past, also when the iterator below is one of the engine.
static void drop_keeps_nothing(void)
{
    JSMemoryUsage before, after;
    js("globalThis.pass = () => { const list = Array.from({ length: 1000 }, () => ({})), pairs = new Map(list.map(x => [x, x]));"
       "    return list.values().drop(900).next().done || pairs.entries().drop(900).next().done || new Set(list).values().drop(2000).next().done; }; pass();");
    JS_RunGC(rt);
    JS_ComputeMemoryUsage(rt, &before);
    CHECK(holds("pass()"));
    JS_RunGC(rt);
    JS_ComputeMemoryUsage(rt, &after);
    CHECK(after.obj_count - before.obj_count < 100);
    js("delete globalThis.pass");
}

/// `Reflect.defineProperty()` answers `false` for a property that cannot be, but not for a value of a typed array that cannot be converted. Whatever
/// its `valueOf()` throws comes out, as in Bun, also `null` and an error that only says what a failed allocation says.
static void a_typed_array_passes_on_what_a_conversion_throws(void)
{
    js("globalThis.define = (array, value, index = 0) => { try { return Reflect.defineProperty(array, index, { value, writable: true, enumerable: true, configurable: true }) } catch (e) { return `threw ${e}` } };"
       "globalThis.throwing = (thrown) => ({ valueOf() { throw thrown } });");
    CHECK(holds("[Uint8Array, Int32Array, Float16Array, Float32Array, Float64Array, BigInt64Array].every(T => define(new T(1), throwing(null)) === 'threw null' && define(new T(1), throwing(1)) === 'threw 1'"
                " && define(new T(1), throwing(new RangeError('Out of memory'))) === 'threw RangeError: Out of memory')"));
    CHECK(holds("define(new Uint8Array(1), 1n).startsWith('threw TypeError') && define(new BigInt64Array(1), 1).startsWith('threw TypeError')"));
    CHECK(holds("define(new Uint8Array(1), throwing(1), 5) === false && define(new Uint8Array(1), 7) === true"));
    js("delete globalThis.define; delete globalThis.throwing;");
}

static void a_refused_property_leaves_the_length_of_an_array(void)
{
    CHECK(holds("[Object.preventExtensions, Object.seal, Object.freeze].every(close => { const list = close([1, 2]);"
                "  if (Reflect.defineProperty(list, 7, { value: 1 }) || Reflect.defineProperty(list, 4, { get() {} }) || list.length !== 2) return false;"
                "  try { Object.defineProperty(list, 4, { value: 1 }) } catch (e) { return e instanceof TypeError && list.length === 2 && !(4 in list) } })"));
    CHECK(holds("(() => { const list = Object.preventExtensions([1, , 3]); return !Reflect.defineProperty(list, 1, { value: 2 }) && !Reflect.defineProperty(list, 3, { value: 2 })"
                "  && list.length === 3 && Reflect.defineProperty(list, 0, { value: 9 }) && list[0] === 9 })()"));
    CHECK(holds("(() => { const list = Object.preventExtensions([]); list[0] = 1; return !Reflect.defineProperty(list, 0, { value: 2 }) && list.length === 0 })()"));
    CHECK(holds("(() => { const list = [1]; return Reflect.defineProperty(list, 4, { value: 5 }) && list.length === 5 && list[4] === 5 })()"));
}

static void a_text_beyond_every_bigint_is_compared_by_its_sign(void)
{
    js("globalThis.big = '9'.repeat(400000);"
       "globalThis.all = (text, b) => [text == b, b == text, text < b, text > b, b <= text, b >= text].map(Number).join('');");
    CHECK(holds("all(big, 1n) === '000110' && all('  +' + big + ' ', -1n) === '000110' && all('-' + big, 1n) === '001001'"));
    CHECK(holds("all('0x' + 'f'.repeat(300000), 1n) === '000110' && all('0b' + '1'.repeat(1100000), 1n) === '000110' && all('0o' + '7'.repeat(360000), 1n) === '000110'"));
    CHECK(holds("[big + 'x', '-0x' + 'f'.repeat(300000), big + ' 1', big + '.5'].every(text => all(text, 1n) === '000000')"));
    CHECK(holds("all('0'.repeat(400000) + '1', 1n) === '110011' && all('9'.repeat(100), 10n ** 100n - 1n) === '110011'"));
    CHECK(holds("all('1' + '0'.repeat(315653), 1n) === '000110' && all('-' + '9'.repeat(315700), 1n) === '001001'"));
    CHECK(holds("big != 1n && !(big === 1n) && ![1n].includes(big)"));
    CHECK(holds("(() => { try { BigInt(big) } catch (e) { return e instanceof RangeError } })()"));
    js("delete globalThis.big; delete globalThis.all");
}

/// Each pair is the body of a function and what it returns, as JSON, in the stock Bun.
static const char *const shared_parameters[][2] = {
    { "function f(a = 1, g = () => a) { a = 2; return g(); } return f()", "2" },
    { "function f(a = 1, set = () => { a = 2; }) { set(); return a; } return f()", "2" },
    { "function f(a, g = () => a, set = v => { a = v; }) { a = 2; const x = g(); set(3); return x * 10 + a; } return f(1)", "23" },
    { "function f(a, { g = () => a } = {}) { a = 2; return g(); } return f(1)", "2" },
    { "function f({ a } = { a: 1 }, g = () => a) { a = 2; return g(); } return f()", "2" },
    { "function f([a, ...b] = [1, 2, 3], g = () => [a, b]) { a = 2; b = 9; return g(); } return f()", "[2,9]" },
    { "function f({ a = 5, ...r }, g = () => [a, r]) { a = 2; r = 0; return g(); } return f({ z: 1 })", "[2,0]" },
    { "function f(a = 1, g = () => rest, ...rest) { rest = 5; return g(); } return f(1, undefined, 2, 3)", "5" },
    { "function f(a = 1, g = () => rest, ...rest) { var rest; rest.push(1); rest = 5; return g(); } return f(1, undefined, 2, 3)", "[2,3,1]" },
    { "function f(a = 1, g = () => [x, y], ...[x, y]) { x = 5; return g(); } return f(1, undefined, 2, 3)", "[5,3]" },
    { "return ((a = 1, g = () => a) => { a = 2; return g(); })()", "2" },
    { "return ((a = 1, g = () => a) => (a = 2, g()))()", "2" },
    { "return ({ f(a = 1, g = () => a) { a++; return g(); } }).f()", "2" },
    { "class C { constructor(a = 1, g = () => a) { a = 2; this.v = g(); } } return new C().v", "2" },
    { "class B {} class C extends B { constructor(a = 1, g = () => [a, typeof this]) { a = 2; super(); this.v = g(); } } return new C().v", "[2,\"object\"]" },
    { "class C { #p = 3; f(a = this.#p, g = () => a + this.#p) { a = 2; return g(); } } return new C().f()", "5" },
    { "class C { static f(a = 1, g = () => a) { a = 2; return g(); } } return C.f()", "2" },
    { "function* f(a = 1, g = () => a) { a = 2; yield g(); a = 3; yield g(); } return [...f()]", "[2,3]" },
    { "function* f(o, a = 1, s = o.s = v => { a = v; }) { yield a; } const o = {}; const i = f(o); o.s(7); return i.next().value", "7" },
    { "\"use strict\"; const f = (a = 1, g = () => a) => { a = 2; return g(); }; return f()", "2" },
    { "function f(a = 1, g = () => a) { var a = 2; return [g(), a]; } return f()", "[1,2]" },
    { "function f(a = 1, g = () => a) { var a; return [g(), a]; } return f()", "[1,1]" },
    { "function f(a = 1, g = () => a) { var a; a = 5; return [g(), a]; } return f()", "[1,5]" },
    { "function f({ a } = { a: 1 }, g = () => a) { var a; const b = a; a = 5; return [g(), a, b]; } return f()", "[1,5,1]" },
    { "function f(a = 1, g = () => a) { { var a = 2; } return [g(), a]; } return f()", "[1,2]" },
    { "function f(a = 1, g = () => a) { for (var a = 2; a < 5; a++); return [g(), a]; } return f()", "[1,5]" },
    { "function f(a = 1, g = () => a) { for (var a of [7, 8]); return [g(), a]; } return f()", "[1,8]" },
    { "function f(a = 1, g = () => a) { for (a of [7, 8]); return [g(), a]; } return f()", "[8,8]" },
    { "function f(a = 1, s = v => { a = v; }) { var a; s(9); return a; } return f()", "1" },
    { "function f(a = 1, b = a) { a = 2; return a * 10 + b; } return f()", "21" },
    { "function f(a = 1, b = (a = 5)) { return [a, b]; } return f()", "[5,5]" },
    { "function f(a = 1, b = (a = 5)) { var a; return [a, b]; } return f()", "[5,5]" },
    { "function f(a = 1, b = a++) { return [a, b]; } return f()", "[2,1]" },
    { "function f(a, b = a += 5) { return [a, b]; } return f(1)", "[6,6]" },
    { "function f(a, s = () => { a = 9; }, c = s()) { return a; } return f(1)", "9" },
    { "function f(a, s = () => { a = 9; }, c = s()) { var a; return a; } return f(1)", "9" },
    { "function f({ a }, b = (a = 5)) { return [a, b]; } return f({ a: 1 })", "[5,5]" },
    { "function f(a = 1, g = () => a) { function a() {} return [g(), typeof a]; } return f()", "[1,\"function\"]" },
    { "function f(a = 1, g = () => a) { { function a() {} } return [g(), typeof a]; } return f()", "[1,\"number\"]" },
    { "function f({ a } = { a: 1 }, g = () => a) { { function a() {} } return [g(), typeof a]; } return f()", "[1,\"number\"]" },
    { "function f({ a } = { a: 1 }, g = () => a) { function a() {} return [g(), typeof a]; } return f()", "[1,\"function\"]" },
    { "function f({ a }, b) { { function a() {} } return typeof a; } return f({ a: 1 })", "\"number\"" },
    { "function f(a = 1, g = () => a) { function a() { return a; } return [g(), typeof a()]; } return f()", "[1,\"function\"]" },
    { "function f(a = 1, g = () => a) { function a() {} a = 3; return [g(), a]; } return f()", "[1,3]" },
    { "function f(a = 1, g = () => a) { return [() => { a = 5; }, () => a, g]; } const [s, r, g] = f(); s(); return [r(), g()]", "[5,5]" },
    { "function f(a = 1, g = () => a) { return [() => { a++; }, () => a, g]; } const x = f(), y = f(10); x[0](); y[0](); y[0](); return [x[1](), x[2](), y[1](), y[2]()]", "[2,2,12,12]" },
    { "function f(a = 1, s = v => { a = v; }) { const r = []; for (let i = 0; i < 3; i++) r.push(() => a + i); s(10); return r.map(x => x()); } return f()", "[10,11,12]" },
    { "function f(a = 1, g = () => arguments) { arguments[0] = 9; return [a, g()[0], arguments.length]; } return f(3)", "[3,9,1]" },
    { "function f(a = 1, g = () => a) { a = 2; return [arguments[0], arguments.length, g()]; } return f(5)", "[5,1,2]" },
    { "function f(a, g = () => arguments) { arguments = 4; return g(); } return f(5)", "4" },
    { "function f(a, g = () => arguments) { var arguments = 4; return [g().length, arguments]; } return f(5)", "[1,4]" },
    { "function f(a, g = () => arguments) { var arguments; return [g().length, arguments.length]; } return f(5)", "[1,1]" },
    { "function f(a, g = () => arguments) { var arguments; return g() === arguments; } return f(5)", "true" },
    { "function f(a, g = () => arguments) { function arguments() {} return [typeof g(), typeof arguments]; } return f(5)", "[\"object\",\"function\"]" },
    { "function f(a = 1) { var arguments; return arguments.length; } return f(5, 6)", "2" },
    { "function f(a = 1) { function arguments() {} return typeof arguments; } return f(5, 6)", "\"function\"" },
    { "function f(a = 1) { let arguments = 3; return arguments; } return f(5, 6)", "3" },
    { "function f(arguments = 1, g = () => arguments) { arguments = 2; return g(); } return f()", "2" },
    { "function f(arguments, g = () => arguments) { return [arguments, g()]; } return f(7)", "[7,7]" },
    { "function f(arguments, g = () => arguments) { eval(\"\"); arguments = 3; return [arguments, g()]; } return f(7)", "[3,3]" },
    { "function f({ arguments }, g = () => arguments) { return [arguments, g()]; } return f({ arguments: 7 })", "[7,7]" },
    { "function f(a, b = (arguments = 3)) { return [arguments, b]; } return f(7)", "[3,3]" },
    { "function f(a, b = (arguments = 3)) { var arguments; return [arguments, b]; } return f(7)", "[3,3]" },
    { "function f(a, b = arguments.length) { return [arguments.length, b]; } return f(7)", "[1,1]" },
    { "function f(a = 1, g = () => a) { eval(\"a = 2\"); return [g(), a]; } return f()", "[2,2]" },
    { "function f(a = 1, g = () => a) { eval(\"var a = 2\"); return [g(), a]; } return f()", "[1,2]" },
    { "function f(a = 1, g = () => a) { eval(\"var a\"); return [g(), a]; } return f()", "[1,\"undefined\"]" },
    { "function f(a = 1, g = () => a) { const h = () => a; eval(\"var a = 2\"); return [g(), a, h()]; } return f()", "[1,2,2]" },
    { "function f(a = 1, g = () => a) { var a; eval(\"var a = 2\"); return [g(), a]; } return f()", "[1,2]" },
    { "function f(a = 1, g = () => a) { eval(\"function a() {}\"); return [typeof g(), typeof a]; } return f()", "[\"number\",\"function\"]" },
    { "function f(a = 1, g = () => a) { eval(\"let a = 2\"); return [g(), a]; } return f()", "[1,1]" },
    { "function f(a = 1, g = () => a) { \"x\"; return eval(\"a = 2; g()\"); } return f()", "2" },
    { "function f(a = 1, g = () => a) { return eval(\"(() => { a = 2; return g(); })()\"); } return f()", "2" },
    { "function f(a = 1, g = () => a) { return eval(\"eval('a = 2; g()')\"); } return f()", "2" },
    { "function f(a = 1, g = () => a) { return (() => eval(\"a = 2; g()\"))(); } return f()", "2" },
    { "function f(a = 1, g = eval(\"() => a\")) { a = 2; return g(); } return f()", "2" },
    { "function f(a = 1, g = () => eval(\"a\")) { a = 2; return g(); } return f()", "2" },
    { "function f(a = 1, g = s => eval(s)) { g(\"a = 4\"); return a; } return f()", "4" },
    { "function f(a = 1, g = s => eval(s)) { var a; g(\"a = 4\"); return [a, g(\"a\")]; } return f()", "[1,4]" },
    { "function f(a = 1, g = eval(\"() => a\")) { var a = 2; return [g(), a]; } return f()", "[1,2]" },
    { "function f(a = 1, b = eval(\"var z = 3; z\")) { return [typeof z, b]; } return f()", "[\"number\",3]" },
    { "function f(a = 1, b = eval(\"var z = 3; () => z\")) { var z = 4; return [b(), z]; } return f()", "[3,4]" },
    { "function f(a = 1, b = eval(\"var z = 3; () => z\")) { z = 4; return [b(), z]; } return f()", "[4,4]" },
    { "function f(a = eval(\"var z = 3; () => z\"), b = () => z) { z = 4; return [a(), b()]; } return f()", "[4,4]" },
    { "function f(a = 1) { eval(\"var arguments = 3\"); return arguments; } return f()", "3" },
    { "function f(a = 1, g = () => arguments) { eval(\"var arguments = 3\"); return [typeof g(), arguments]; } return f()", "[\"object\",3]" },
    { "function f(a = 1, g = () => arguments) { eval(\"arguments = 3\"); return [g(), arguments]; } return f()", "[3,3]" },
    { "function f(a = 1, g = () => arguments) { eval(\"\"); arguments = 3; return [g(), arguments]; } return f()", "[3,3]" },
    { "function f(a = 1, g = eval(\"() => arguments\")) { arguments = 3; return [g(), arguments]; } return f()", "[3,3]" },
    { "function f(a = 1, g = eval(\"() => arguments\")) { var arguments = 3; return [typeof g(), arguments]; } return f()", "[\"object\",3]" },
    { "\"use strict\"; function f(a = 1, g = () => a) { eval(\"var a = 2\"); return [g(), a]; } return f()", "[1,1]" },
    { "\"use strict\"; function f(a = 1, g = () => a) { eval(\"a = 2\"); return [g(), a]; } return f()", "[2,2]" },
    { "\"use strict\"; function f(a = 1, g = eval(\"() => a\")) { a = 2; return [g(), a]; } return f()", "[2,2]" },
    { "\"use strict\"; function f(a = 1, g = eval(\"() => arguments\")) { return [g().length, eval(\"arguments\").length, g() === arguments]; } return f(1)", "[1,1,true]" },
    { "\"use strict\"; function f(a = 1, g = eval(\"() => arguments\")) { return eval(\"(() => { return [a, g() === arguments]; })()\"); } return f(1)", "[1,true]" },
    { "return (function f(f = 1) { return f; })()", "1" },
    { "return (function f(f = 1) { eval(\"\"); return f; })()", "1" },
    { "return (function f(f) { eval(\"\"); return f; })(1)", "1" },
    { "return (function f(f) { return eval(\"f\"); })(1)", "1" },
    { "return (function f(f = 1, g = () => f) { eval(\"f = 2\"); return g(); })()", "2" },
    { "return typeof (function f(a = f) { return a; })()", "\"function\"" },
    { "return typeof (function f(a = () => f) { var f = 3; return a(); })()", "\"function\"" },
    { "return typeof (function f(a = () => f) { var f; return f; })()", "\"undefined\"" },
    { "return (function f(a = () => f) { f = 1; return typeof a(); })()", "\"function\"" },
    { "function f(a = () => b, b = 1) { return a(); } return f()", "1" },
    { "var x = 0; function f(a = () => x) { var x = 1; return [a(), x]; } return f()", "[0,1]" },
    { "var x = 0; function f(a = () => x) { x = 1; return [a(), x]; } return f()", "[1,1]" },
    { "var x = 0; function f(a = () => x) { let x = 1; return [a(), x]; } return f()", "[0,1]" },
    { "var x = 0; function f(a = eval(\"() => x\")) { var x = 1; return [a(), x]; } return f()", "[0,1]" },
    { "var x = 0; function f(a = 1, b = () => x) { eval(\"var x = 1\"); return [b(), x]; } return f()", "[0,1]" },
    { "function f(a = 1) { { let a = 5; } return a; } return f()", "1" },
    { "function f(a = 1) { try { throw 4; } catch (a) { var a = 3; } return a; } return f()", "1" },
    { "function f(a = 1, g = () => a) { try { throw 4; } catch (a) { var a = 3; } return [a, g()]; } return f()", "[1,1]" },
    { "function f(a = 1, g = () => a) { with ({ a: 5 }) { a = 6; } return [a, g()]; } return f()", "[1,1]" },
    { "function f(a = 1, g = () => a) { with ({}) { a = 6; } return [a, g()]; } return f()", "[6,6]" },
    { "function f(a = 1, g = () => a) { with ({ a: 5 }) { var a = 6; } return [a, g()]; } return f()", "[1,1]" },
    { "function f(o, a = 1, g = () => { with (o) return a; }) { a = 2; return g(); } return [f({}), f({ a: 9 })]", "[2,9]" },
    { "function f(a = 1, g = () => a) { ({ a } = { a: 3 }); return g(); } return f()", "3" },
    { "function f(a = 1, g = () => a) { [a] = [3]; a += 2; a **= 2; a ??= 1; return g(); } return f()", "25" },
    { "function f(a = 1, g = () => a) { return [a++, ++a, a--, g(), typeof a, delete a]; } return f()", "[1,3,3,2,\"number\",false]" },
    { "function f(a = 1, g = () => a) { try { a = 2; throw 0; } catch { return g(); } finally { a = 8; } } return f()", "2" },
    { "function f(a = 1, g = () => a) { return () => () => { a = 4; return g(); }; } return f()()()", "4" },
    { "function f(a = 1, g = (b = () => a) => { a = 3; return b(); }) { a = 2; return [g(), a]; } return f()", "[3,3]" },
    { "function f(a = 1, g = class { static m() { return a; } }) { a = 2; return g.m(); } return f()", "2" },
    { "function f(a = 1, g = class { x = a; }) { a = 2; return new g().x; } return f()", "2" },
    { "function f(a = 1, g = { get x() { return a; } }) { a = 2; return g.x; } return f()", "2" },
    { "function f(a = 1, g = function () { return a; }) { a = 2; return g(); } return f()", "2" },
    { "function f(a = 1, g = function* () { yield a; }) { a = 2; return [...g()]; } return f()", "[2]" },
    { "return Function(\"a = 1, g = () => a\", \"a = 2; return g();\")()", "2" },
    { "return Function(\"a = 1\", \"g = () => a\", \"var a = 2; return [a, g()];\")()", "[2,1]" },
    { "return Function(\"{ a } = { a: 1 }\", \"g = () => a\", \"a = 2; return [a, g()];\")()", "[2,2]" },
    { "return Object.getPrototypeOf(function* () {}).constructor(\"a = 1, g = () => a\", \"a = 2; yield g();\")().next().value", "2" },
    { "function f(a, b = 1) {} function g(a = 1, b) {} function h({ a }, [b], ...c) {} return [f.length, g.length, h.length]", "[1,0,2]" },
    { "function f(n, g = () => n) { if (n === 0) return g(); n--; return f(n) + g(); } return f(4)", "6" },
    { "function f(a = 1, g = () => a) { return a; } return [f(), f(undefined), f(null), f(0)]", "[1,1,null,0]" },
    { "function f(a = 1, g = () => a) { a = {}; const w = a; return g() === w; } return f()", "true" },
    { "function f(a, b = 1) { a = 5; return [a, arguments[0]]; } return f(1)", "[5,1]" },
    { "function f(a, b = () => a) { delete arguments[0]; return [a, b()]; } return f(1)", "[1,1]" },
    { "function f(this_ = this, g = () => this) { return g() === this_; } return f.call({})", "true" },
    { "function f(t = new.target, g = () => new.target) { return [typeof t, typeof g()]; } return [f(), new f()]", "[[\"undefined\",\"undefined\"],[\"function\",\"function\"]]" },
    { "return ({ __proto__: { m() { return 4; } }, m(a = super.m(), g = () => super.m() + a) { a = 1; return g(); } }).m()", "5" },
    { "function f(a = 1, g = () => a) { switch (1) { case 1: a = 2; } label: { a = 3; break label; } return g(); } return f()", "3" },
    { "function f(a = 1, g = () => a) { if (a) var b = a; a = 7; return [b, g()]; } return f()", "[1,7]" },
    { "function f(a = 1) { if (true) function a() {} return typeof a; } return f()", "\"number\"" },
    { "function f(a = 1) { a: for (;;) { break a; } return a; } return f()", "1" },
    { "function f(a = 1, g = () => a) { var { a } = { a: 4 }; return [a, g()]; } return f()", "[4,1]" },
    { "function f(a = 1, g = () => a) { var [a, b = a] = [4]; return [a, b, g()]; } return f()", "[4,4,1]" },
    { "function f(yield_ = 1, g = () => yield_) { yield_ = 3; return g(); } return f()", "3" },
    { "function* f(a = 1, g = () => a) { function a() {} yield typeof g(); } return f().next().value", "\"number\"" },
    { "function* f(a = 1, g = () => arguments) { var arguments = 3; yield typeof g(); } return f().next().value", "\"object\"" },
    { "var x = 0; function* f(a = 1, g = () => x) { var x = 2; yield g(); } return f().next().value", "0" },
    { "var x = 0; function* f(a = 1, g = () => x) { x = 2; yield g(); } return f().next().value", "2" },
    { "function* f(a = 1, g = () => a) { eval(\"var a = 2\"); yield g(); yield a; } return [...f()]", "[1,2]" },
    { "function f(a, { [keep(() => a)]: y }) { var a = 2; return k(); } var k; function keep(g) { k = g; return \"y\"; } return f(1, {})", "1" },
    { "function f(a, { [keep(() => a)]: y }) { a = 2; return k(); } var k; function keep(g) { k = g; return \"y\"; } return f(1, {})", "2" },
    { "function f({ [keep(() => x)]: y }) { var x = 2; return k(); } var x = 1; var k; function keep(g) { k = g; return \"y\"; } return f({})", "1" },
    { "class A { static { var a = 1; } f(a = 1, g = () => a) { return (() => { var b = a; a = 4; return [b, g()]; })(); } } return new A().f()", "[1,4]" },
    { "function f(a = 1, g = () => a) { var o = { a }; ({ a = 3 } = {}); return [o.a, g(), a]; } return f()", "[1,3,3]" },
    { "function f(a = 1, g = () => a) { eval(\"var a = 2; var b = () => a\"); a = 3; return [g(), a, b(), delete a, a]; } return f()", "[1,3,3,true,1]" },
    { "function f(a = 1, g = () => a) { eval(\"var a = 2\"); return (() => { a = 7; return [g(), a]; })(); } return f()", "[1,7]" },
    { "function f(a = 1, g = () => a) { eval(\"var a = 2\"); return eval(\"(() => { a = 7; return [g(), a]; })()\"); } return f()", "[1,7]" },
    { "function f(a = 1, g = () => a) { eval(\"var a = 2\"); a++; typeof a; return [g(), a]; } return f()", "[1,3]" },
    { "function f(a = 1, g = () => a) { return (() => { eval(\"var a = 2\"); return [g(), a]; })().concat(a); } return f()", "[1,2,1]" },
    { "function f(a = 1, g = () => a) { eval(\"eval('var a = 2')\"); return [g(), a]; } return f()", "[1,2]" },
    { "function f(a = 1, g = () => a) { eval(\"function h() { return a; }\"); a = 2; return [g(), h()]; } return f()", "[2,2]" },
    { "function f(a = 1, g = () => a) { eval(\"for (var a of [4, 5]);\"); return [g(), a]; } return f()", "[1,5]" },
    { "function f(a = 1, g = () => a) { eval(\"{ function a() {} }\"); return [typeof g(), typeof a]; } return f()", "[\"number\",\"function\"]" },
    { "function f({ a } = { a: 1 }, g = () => a) { eval(\"var a = 2\"); return [g(), a]; } return f()", "[1,2]" },
    { "\"use strict\"; function f(b) { var r = eval(\"var b = 5; eval('() => b')\"); return r(); } return f(1)", "5" },
    { "\"use strict\"; function f(b) { var r = eval(\"var b = 5; eval('b')\"); return r; } return f(1)", "5" },
    { "\"use strict\"; function f(b) { var r = eval(\"var b = 5; () => b\"); return r(); } return f(1)", "5" },
    { "\"use strict\"; function f(b, c = 1) { var r = eval(\"var b = 5; eval('() => b')\"); return r(); } return f(1)", "5" },
    { "\"use strict\"; function f(b, c = 1) { var r = eval(\"let b = 5; eval('() => b')\"); return r(); } return f(1)", "5" },
    { "\"use strict\"; function f() { var b = 1; var r = eval(\"var b = 5; eval('() => b')\"); return r(); } return f(1)", "5" },
    { "\"use strict\"; function f() { let b = 1; var r = eval(\"var b = 5; eval('() => b')\"); return r(); } return f(1)", "5" },
    { "\"use strict\"; function f(b) { var r = eval(\"var b = 5; b\"); return r; } return f(1)", "5" },
    { "function f(b) { \"use strict\"; return eval(\"var b = eval('() => b'); b\"); } return typeof f(1)", "\"function\"" },
    { "function f(arguments) { eval(\"\"); return typeof arguments; } return f(1)", "\"number\"" },
    { "function f({ arguments }) { eval(\"\"); return typeof arguments; } return f({ arguments: 1 })", "\"number\"" },
    { "function f(arguments) { return (() => eval(\"typeof arguments\"))(); } return f(1)", "\"number\"" },
    { "function f(arguments) { arguments = 2; return eval(\"arguments\"); } return f(1)", "2" },
    { "function f(a, b) { eval(\"\"); arguments[0] = 5; b = 6; return [a, arguments[1]]; } return f(1, 2)", "[5,6]" },
    { "function f(a, b) { arguments[0] = 5; b = 6; return [a, arguments[1]]; } return f(1, 2)", "[5,6]" },
};

static void a_parameter_is_one_variable(void)
{
    js("globalThis.told = (key, value) => value === undefined ? 'undefined' : typeof value === 'function' ? 'function ' + value.name : value;"
       "globalThis.seen = text => { try { return JSON.stringify((0, eval)('(function () { ' + text + '\\n})')(), told) } catch (error) { return error.name } }; 0");
    for (size_t i = 0; i < countof(shared_parameters); i++) {
        give("form", lk_own(ctx, JS_NewString(ctx, shared_parameters[i][0])));
        give("right", lk_own(ctx, JS_NewString(ctx, shared_parameters[i][1])));
        bool is_right = holds("seen(form) === right");
        if (!is_right)
            printf("     %s\n", shared_parameters[i][0]);
        CHECK(is_right);
    }
}

static void a_waiting_function_shares_its_parameters(void)
{
    js("globalThis.answers = [];"
       "(async (a = 1, g = () => a) => { a = 2; await 0; answers.push(g()); a = 3; answers.push(g()) })();"
       "(async function ({ a } = { a: 1 }, g = () => a) { await 0; a = 4; await 0; answers.push(g()) })();"
       "(async () => { for await (const x of (async function* (a = 1, g = () => a) { a = 5; yield g(); a = 6; yield g() })()) answers.push(x) })();"
       "(async (a = 1, g = () => a) => { var a = 7; await 0; answers.push(g() + 10 * a) })(); 0");
    jobs();
    CHECK(holds("answers.sort().join() === '2,3,4,5,6,71'"));
    CHECK(holds("(() => { const o = {}, i = (function* (a = 1, s = o.s = v => { a = v }) { yield a })(); o.s(7); return i.next().value })() === 7"));
    CHECK(holds("(() => { const o = {}, i = (function* (a = 1, s = o.s = v => { a = v }) { var a; yield a })(); o.s(7); return i.next().value })() === 1"));
    js("delete globalThis.answers");
}

static void a_parameter_is_not_declared_again(void)
{
    CHECK(holds("['{ a }, b = 1', '{ a }', 'b = 1, ...[a]', 'a = 1', 'a', '[a]', '{ b: a }', '...a'].every(list => ['let a', 'const a = 1', 'class a {}'].every(body => seen(`function f(${list}) { ${body} }`) === 'SyntaxError'))"));
    CHECK(holds("['{ a }, b = 1', '{ a }', 'a = 1', 'a'].every(list => seen(`function f(${list}) { { let a } { class a {} } var a; return 1 } return f({ a: 2 })`) === '1')"));
    CHECK(holds("seen('function f({ [(() => a)()]: y }, a) {} f({}, 1)') === 'ReferenceError' && seen('function f(a = a) {} f()') === 'ReferenceError' && seen('function f(a = () => b, b = a()) {} f()') === 'ReferenceError'"));
    CHECK(holds("['a = 1, b = eval(\"var a\")', 'b = eval(\"var a\"), a', 'a = eval(\"var arguments\")'].every(list => seen(`function f(${list}) {} f()`) === 'SyntaxError')"));
    js("delete globalThis.told; delete globalThis.seen; delete globalThis.form; delete globalThis.right");
}

static void eval_keeps_a_var_that_is_there(void)
{
    CHECK(holds("(0, eval)(\"(function () { eval('var q = 1'); eval('var q, r'); return q === 1 && r === undefined })()\")"));
    CHECK(holds("(0, eval)(\"(function () { eval('var q = 1'); eval('var q = q + 1'); return q === 2 })()\")"));
    CHECK(holds("(0, eval)(\"(function (a = 1) { eval('var a = 2'); eval('var a'); return a === 2 })()\")"));
    CHECK(holds("(0, eval)(\"(function () { eval('var q = 1'); delete q; eval('var q'); return q === undefined })()\")"));
}

static void a_number_is_ordered_beside_a_bigint(void)
{
    js("globalThis.wrong = () => {"
       "  const numbers = [-Infinity, -Number.MAX_VALUE, -1e300, -(2 ** 64), -(2 ** 63), -(2 ** 53), -2147483649, -2147483648, -3, -2, -1.5, -1, -0.5, -5e-324];"
       "  numbers.push(-0, ...numbers.map(n => -n), NaN);"
       "  const sizes = [0n, 1n, 2n, 3n, 2147483647n, 2147483649n, 2n ** 53n + 1n, 2n ** 63n - 1n, 2n ** 63n, 2n ** 64n, 2n ** 64n + 1n, 2n ** 1023n, 2n ** 1100n, 10n ** 300n];"
       "  const order = (n, b) => { if (n !== n) return NaN; if (!isFinite(n)) return n > 0 ? 1 : -1; const i = BigInt(Math.floor(n)); return i < b ? -1 : i > b ? 1 : n > Math.floor(n) ? 1 : 0 };"
       "  for (const n of numbers) for (const b of [...sizes, ...sizes.map(x => -x)]) { const o = order(n, b), got = [n < b, n <= b, n > b, n >= b, n == b, b < n, b <= n, b > n, b >= n, b == n];"
       "    const want = [o < 0, o <= 0, o > 0, o >= 0, o === 0, o > 0, o >= 0, o < 0, o <= 0, o === 0]; if (got.join() !== want.join()) return n + ' ' + b } return '' }; undefined");
    CHECK(holds("wrong() === ''"));
    CHECK(holds("!(-0.5 < -1n) && -2147483649 < -1n && !(-1n < -2147483649) && -1n < -0.5 && '-0.5' > -1n === false"));
    js("delete globalThis.wrong");
}

static void a_next_of_another_realm_makes_its_pairs_there(void)
{
    JSContext *other = JS_NewContext(rt);
    const char *text = "({ map: new Map([[1, 2]]), set: new Set([1]), list: [1], Array, TypeError })";
    JSValue made = JS_Eval(other, text, strlen(text), "other.js", JS_EVAL_TYPE_GLOBAL);
    give("other", lk_own(ctx, made));
    CHECK(holds("(() => { const first = from => { for (const value of from) return value }, { Array: Theirs } = other;"
                "  return [other.map, other.map.entries(), other.set.entries(), other.list.entries()].every(from => first(from) instanceof Theirs)"
                "    && [...other.map][0] instanceof Theirs && Array.from(other.map)[0] instanceof Theirs && first(new Map([[1, 2]])) instanceof Array })()"));
    CHECK(holds("(() => { const next = other.map[Symbol.iterator]().next;"
                "  try { for (const value of { [Symbol.iterator]: () => ({ next }) }) value } catch (e) { return e instanceof other.TypeError } })()"));
    CHECK(holds("(() => { const first = from => { for (const value of from) return value }, { Array: Theirs } = other; let right = 0;"
                "  for (let i = 0; i < 5000; i++) right += first(other.map) instanceof Theirs && first(other.set.entries()) instanceof Theirs && first(new Map([[1, 2]])) instanceof Array;"
                "  return right === 5000 })()"));
    js("delete globalThis.other");
    JS_FreeContext(other);
}

static void nothing_does_not_ask_its_key(void)
{
    js("globalThis.asked = code => { const log = [], key = { toString() { log.push('key'); return 'x' } }, value = () => { log.push('value'); return 1 };"
       "  try { new Function('key', 'value', code)(key, value) } catch (e) { return e.constructor.name + ' ' + log.join() } return 'ran ' + log.join() }; undefined");
    CHECK(holds("['null', 'undefined'].every(base => ['B[key] = value()', \"'use strict'; B[key] = value()\", '[B[key]] = [value()]', 'for (B[key] of [value()]);']"
                "  .every(code => asked(code.replace('B', base)) === 'TypeError value'))"));
    CHECK(holds("['null', 'undefined'].every(base => ['delete B[key]', 'B[key] += 1', 'B[key]++', 'return B[key]'].every(code => asked(code.replace('B', base)) === 'TypeError '))"));
    CHECK(holds("asked(\"'s'[key] = value()\") === 'ran value,key' && asked('const o = {}; o[key] = value(); delete o[key]') === 'ran value,key,key'"));
    js("delete globalThis.asked");
}

static void accessors_come_through_a_proxy(void)
{
    js("globalThis.through = new Proxy({ get a() { return 1 }, set b(value) {}, c: 3 }, { getOwnPropertyDescriptor: Reflect.getOwnPropertyDescriptor });"
       "globalThis.shape = (object, name) => { const d = Object.getOwnPropertyDescriptor(object, name); return Object.keys(d).join() + ' ' + typeof d.get + ' ' + typeof d.set };");
    CHECK(holds("shape(through, 'a') === 'get,set,enumerable,configurable function undefined'"));
    CHECK(holds("shape(through, 'b') === 'get,set,enumerable,configurable undefined function'"));
    CHECK(holds("Object.getOwnPropertyDescriptor(through, 'c').value === 3 && Object.getOwnPropertyDescriptors(through).a.get.call() === 1"));
    CHECK(holds("shape(new Proxy({}, { getOwnPropertyDescriptor: () => ({ get: undefined, configurable: true }) }), 'x') === 'get,set,enumerable,configurable undefined undefined'"));
    js("delete globalThis.through; delete globalThis.shape");
}

static void an_iterator_that_fails_is_not_closed(void)
{
    js("globalThis.closed = 0;"
       "globalThis.users = [i => new Map(i), i => new Set(i), i => new WeakMap(i), i => new WeakSet(i), i => Array.from(i), i => [...i], i => Math.max(...i), i => new Array(...i),"
       "  i => Object.fromEntries(i), i => Uint8Array.from(i), i => new Uint8Array(i), i => Math.sumPrecise(i), i => Map.groupBy(i, x => x), i => Object.groupBy(i, x => x),"
       "  i => { const [a] = i }, i => { const [...a] = i }, i => { for (const x of i); }, i => new AggregateError(i)];"
       "globalThis.fails = (iterator, error) => users.every(use => { closed = 0; try { use({ [Symbol.iterator]: () => iterator }) } catch (caught) { return closed === 0 && (caught === error || caught instanceof error) } });");
    CHECK(holds("fails({ next() { throw TypeError() }, return() { closed++; return {} } }, TypeError)"));
    CHECK(holds("fails({ next() { return 1 }, return() { closed++; return {} } }, TypeError)"));
    CHECK(holds("fails({ get next() { throw RangeError() }, return() { closed++; return {} } }, RangeError)"));
    CHECK(holds("[i => new Map(i), i => Object.fromEntries(i), i => new WeakSet(i), i => Array.from(i, () => { throw 1 })].every(use => { closed = 0;"
                "  try { use({ [Symbol.iterator]: () => ({ next: () => ({ value: 1, done: false }), return() { closed++; return {} } }) }) } catch { return closed === 1 } })"));
    CHECK(holds("(() => { closed = 0; const inner = () => { let i = 0; return { [Symbol.iterator]() { return this }, next: () => ({ value: i, done: i++ > 1 }), return() { closed++; return {} } } };"
                "  return [1, 2].values().flatMap(inner).toArray().join() === '0,1,0,1' && closed === 0 && [1].values().flatMap(inner).take(1).toArray().join() === '0' && closed === 1 })()"));
    CHECK(holds("[Object, Map].every(owner => { closed = 0; try { owner.groupBy({ [Symbol.iterator]: () => ({ next: () => ({ value: 1, done: false }), return() { closed++; return {} } }) }, () => { throw 5 }) }"
                "  catch (error) { return error === 5 && closed === 1 } })"));
    js("delete globalThis.closed; delete globalThis.users; delete globalThis.fails");
}

/// The arguments behind `new` belong to the innermost one that has none yet. What an inner `new` has made is constructed by the outer one and not called.
static void a_new_inside_of_a_new_keeps_its_arguments(void)
{
    js("globalThis.said = []; globalThis.F = function F(...a) { said.push((new.target ? 'new ' : '') + 'F' + a); return function G(...b) { said.push((new.target ? 'new ' : '') + 'G' + b);"
       " return function H(...c) { said.push((new.target ? 'new ' : '') + 'H' + c); }; }; }; F.g = F; globalThis.did = text => { said = []; (0, eval)(text); return said.join(' '); }; 0");
    CHECK(holds("did('new (new F(1))(2)') === 'new F1 new G2' && did('new new F(1)(2)') === 'new F1 new G2' && did('new new F') === 'new F new G' && did('new new F(1)') === 'new F1 new G'"));
    CHECK(holds("did('new new F(1)(2)(3)') === 'new F1 new G2 H3' && did('new new new F(1)(2)(3)') === 'new F1 new G2 new H3' && did('new F(1)(2)(3)') === 'new F1 G2 H3'"));
    CHECK(holds("did('new new F(...[1, 2])(...[3, 4])(5)') === 'new F1,2 new G3,4 H5' && did('new new F(new new F(1)(2))(3)').startsWith('new F1 new G2 new F') && said.at(-1) === 'new G3'"));
    CHECK(holds("did('new F.g(1)(2)') === 'new F1 G2' && did('new new F.g(1)(2)') === 'new F1 new G2' && did('new (F(1))(2)') === 'F1 new G2' && did('new (0, F)(1)(2)') === 'new F1 G2'"));
    CHECK(holds("did('new new F(1)`x`(2)') === 'new F1 Gx new H2' && did('new F(1)`x`') === 'new F1 Gx' && did('new F`x`(1)') === 'Fx new G1'"));
    CHECK(holds("did('({ __proto__: { x: F }, m() { new new super.x(1)(2) } }).m()') === 'new F1 new G2' && did('(class { static #x = F; static m() { new new this.#x(1)(2) } }).m()') === 'new F1 new G2'"));
    CHECK(holds("['new F?.g(1)', 'new F?.(1)', 'new new F(1)?.g(2)', 'new new F(1)?.(2)'].every(text => { try { new Function(text) } catch (e) { return e instanceof SyntaxError"
                " && e.message === 'Cannot call constructor in an optional chain.' } })"));
    CHECK(holds("did('new F(1)?.(2)') === 'new F1 G2' && did('new new F(1)(2)?.(3)') === 'new F1 new G2 H3' && did('new (F?.g)(1)(2)') === 'new F1 G2'"));
    js("delete globalThis.F; delete globalThis.said; delete globalThis.did; 0");
}

static void a_constant_is_not_there_before_its_line(void)
{
    js("globalThis.kinds = (...works) => works.map(work => { try { work(); return 'none' } catch (error) { return error.name } }).join();");
    CHECK(holds("kinds(() => { a = 1; const a = 2 }, () => { const a = 2; a = 1 }, () => { a++; const a = 2 }, () => { const a = 2; a++ }) === 'ReferenceError,TypeError,ReferenceError,TypeError'"));
    CHECK(holds("kinds(() => { const f = () => { a = 1 }; f(); const a = 2 }, () => { const f = () => { a = 1 }; const a = 2; f() }) === 'ReferenceError,TypeError'"));
    CHECK(holds("kinds(() => { [a] = [1]; const a = 2 }, () => { for (a of [1]); const a = 2 }, () => { ({ a } = {}); const a = 2 }, () => { switch (1) { case 0: const a = 1; case 1: a = 2 } })"
                " === 'ReferenceError,ReferenceError,ReferenceError,ReferenceError'"));
    CHECK(holds("kinds(() => { const a = 2; [a] = [1] }, () => { const a = 2; a ??= 1 }, () => { const a = 2; a &&= 1 }, () => { eval('a = 1'); const a = 2 }) === 'TypeError,none,TypeError,ReferenceError'"));
    CHECK(holds("(function named() { named = 1; return typeof named })() === 'function' && kinds(function named() { 'use strict'; named = 1 }) === 'TypeError'"));
    js("delete globalThis.kinds");
}

static void a_method_can_be_named_static(void)
{
    CHECK(holds("String(Object.getOwnPropertyNames((class { static\n() { return 1 } }).prototype).join()) === 'constructor,static'"));
    CHECK(holds("String(new (class { static\n(a) { return a } })().static(2)) === '2'"));
    CHECK(holds("String(new (class { static /* c\n */ (a) { return a } })().static(3)) === '3'"));
    CHECK(holds("String((class { static\nname() { return 4 } }).name()) === '4'"));
    CHECK(holds("String(Object.keys(new (class { static\n= 5 })()).join()) === 'static'"));
    CHECK(holds("String(Object.keys(new (class { static\n; x = 1 })()).join()) === 'static,x'"));
    CHECK(holds("String(Object.keys(new (class { static\n})()).join()) === 'static'"));
    CHECK(holds("String((() => { let r; class A { static\n{ r = 6 } } return r })()) === '6'"));
    CHECK(holds("String((class { static\nstatic\n() { return 7 } }).static()) === '7'"));
    CHECK(holds("String(Object.keys(class { static\nx\n= 8 }).join()) === 'x'"));
}

static void patterns_and_fields_are_parsed_as_in_bun(void)
{
    js("globalThis.parses = text => { try { new Function(text); return true } catch (error) { if (error.name !== 'SyntaxError') throw error; return false } };");
    CHECK(holds("['var { 0, y } = {}', 'function f({ 0, y }) {}', 'var { if } = {}', '({ if y } = {})', 'var { \\'a\\' } = {}', 'var { [1] } = {}'].every(text => !parses(text))"));
    CHECK(holds("['var { 0: x, y } = {}', 'var { if: x } = {}', 'var { \\'a\\': x = 1 } = {}', 'var { [1]: x } = {}'].every(parses)"));
    CHECK(holds("['function f({ a }) { let a }', 'function f([a]) { const a = 1 }', '(({ a }) => { class a {} })', 'function f(b, { a = 1 }) { let a }', 'function f(b = 1, ...[a]) { let a }',"
                " '({ m({ b: { a } }) { let a } })', 'function f(a = 1) { let a }', 'function f(a) { let a }'].every(text => !parses(text))"));
    CHECK(holds("['function f({ a }) { var a; { let a } }', 'function f({ a }) { function a() {} }', 'function f({ a }) { return () => { let a } }', 'function f({ a = () => { let b } }) { let b }',"
                " 'function f({ a: b }) { let a }', 'function f(a = class b {}) { let b }', 'function f({ a = class b {} }) { class b {} }', '(a = class b {}) => { const b = 1 }',"
                " 'function f({ [class b {}]: a }) { let b }'].every(parses)"));
    CHECK(holds("['try {} catch ({ a }) { let a }', 'try {} catch ([a]) { function a() {} }', 'try {} catch (a) { let a }', 'try {} catch ({ a = class {} }) { let a }',"
                " 'try {} catch ([b = class { m() {} }, a]) { const a = 1 }', 'function f({ a = class b {} }) { let a }'].every(text => !parses(text))"));
    CHECK(holds("['try {} catch ({ a }) { { let a } }', 'try {} catch ({ a }) { for (let a of []) { let a } }', 'try {} catch { let a }', 'try {} catch ({ a = class b {} }) { let b; { let a } }'].every(parses)"));
    CHECK(holds("Object.keys(new (class { static\n})).join() === 'static' && Object.keys(new (class { static; get\n})).join() === 'static,get' && Object.keys(class { static static }).join() === 'static'"));
    CHECK(holds("['function f(a = class b {}, b) {}', 'function f(a = class b {}, { b }) {}', '(a = class b {}, b = 1) => {}'].every(parses)"));
    CHECK(holds("['function f({ b }, b) {}', 'function f(b, { b }) {}', 'function f(b = class b {}, b) {}', '(b, a = class b {}, b) => {}'].every(text => !parses(text))"));
    js("delete globalThis.parses");
}

static void a_regexp_is_text_as_in_bun(void)
{
    CHECK(holds("RegExp.escape('\\u00e9 \\ud83d\\ude00\\u00a0') === '\\u00e9\\\\x20\\ud83d\\ude00\\\\xa0' && RegExp.escape('\\ud83d') === '\\\\ud83d' && RegExp.escape('\\ude00\\ud83d') === '\\\\ude00\\\\ud83d'"));
    CHECK(holds("RegExp.escape('\\0\\x1f\\x7f_') === '\\0\\x1f\\x7f_' && RegExp.escape('a1/-$') === '\\\\x611\\\\/\\\\x2d\\\\$' && RegExp.escape('\\t\\n\\u2028\\ufeff') === '\\\\t\\\\n\\\\u2028\\\\ufeff'"));
    CHECK(holds("new RegExp('\\u2028[\\u2029]\\n').source === '\\\\u2028[\\\\u2029]\\\\n' && new RegExp('\\\\\\n\\\\\\u2028\\\\/').source === '\\\\n\\\\u2028\\\\/'"));
    CHECK(holds("[0x2028, 0x2029, 10, 13].every(code => { const c = String.fromCharCode(code); return new RegExp(new RegExp('^\\\\' + c + '$').source).test(c) })"));
}

/// More marks behind one letter than are sorted by moving each to its place. Those of one class keep their order, and the first of the last class
/// still reaches its letter, over all the others.
static void many_marks_are_put_in_order(void)
{
    CHECK(holds("(() => { const n = 100, made = ('e' + '\\u0301\\u0300\\u0316\\u0327'.repeat(n) + 'o\\u0308').normalize('NFD');"
                " return made === 'e' + '\\u0327'.repeat(n) + '\\u0316'.repeat(n) + '\\u0301\\u0300'.repeat(n) + 'o\\u0308' })()"));
    CHECK(holds("(() => { const n = 100, made = ('e' + '\\u0301\\u0300\\u0316'.repeat(n) + 'o\\u0308').normalize();"
                " return made === '\\u00e9' + '\\u0316'.repeat(n) + '\\u0300' + '\\u0301\\u0300'.repeat(n - 1) + '\\u00f6' })()"));
    CHECK(holds("[31, 32, 33, 34].every(n => ('e' + '\\u0301'.repeat(n - 1) + '\\u0316').normalize('NFD') === 'e\\u0316' + '\\u0301'.repeat(n - 1))"));
    CHECK(holds("('\\u0301'.repeat(40) + 'e\\u0301').normalize() === '\\u0301'.repeat(40) + '\\u00e9' && '\\u1fb7'.repeat(9000).normalize('NFD').normalize() === '\\u1fb7'.repeat(9000)"));
}

static void a_name_after_a_name_is_found(void)
{
    CHECK(holds("/\\k<n>(?<m>(?<n>a))/.exec('a').groups.n === 'a' && /(?:\\k<n>x)?(?<m>(?<n>a))\\2/.exec('aa')[2] === 'a'"));
    CHECK(holds("(() => { const found = /(?<m>(?<n>a)(b))\\k<n>(c)/.exec('abac'); return found.length === 5 && found.groups.n === 'a' && found[3] === 'b' && found[4] === 'c' })()"));
    CHECK(holds("(() => { try { new RegExp('\\\\k<n>(?<m>(?<o>a))'); return false } catch (error) { return error instanceof SyntaxError } })()"));
    CHECK(holds("(() => { const old = new ArrayBuffer(8, { maxByteLength: 16 }), other = old.transfer(4); return old.maxByteLength === 0 && old.resizable && other.maxByteLength === 16 })()"));
    CHECK(holds("Array.from({ [Symbol.iterator]: null, length: 2, 0: 'a', 1: 'b' }).join() === 'a,b'"));
}

static bool is_fast(const char *list)
{
    JSValueConst value = lk_decode(js(list));
    return JS_VALUE_GET_OBJ(value)->fast_array;
}

/// Taking away the last element of a list leaves it as it is inside, and so does all that shortens a list from its end. What the place of the element says then is what a
/// hole says, also when a prototype has something there.
static void a_list_that_gets_shorter_stays_fast(void)
{
    js("globalThis.a = [1, 2, 3, 4, 5]; globalThis.gone = a.splice(1, 2); 0");
    CHECK(is_fast("a") && holds("a.join() === '1,4,5' && a.length === 3 && gone.join() === '2,3' && a.push(6) === 4 && a.indexOf(6) === 3"));
    CHECK(is_fast("a") && holds("a.splice(3, 1)[0] === 6 && a.splice(0, 0, 7, 8).length === 0 && a.join() === '7,8,1,4,5' && a.splice(0, 5).length === 5 && a.length === 0 && a.push(1) === 1"));
    js("a = [1, 2, 3]; 0");
    CHECK(holds("delete a[2] && a.length === 3 && !(2 in a) && a[2] === undefined && Object.keys(a).join() === '0,1' && JSON.stringify(a) === '[1,2,null]'") && is_fast("a"));
    CHECK(holds("(() => { let seen = 0; a.forEach(() => seen++); for (const x of a) seen += 10; return seen === 32 })()"));
    CHECK(holds("(() => { Array.prototype[2] = 'below'; const seen = [a[2], 2 in a, a.at(-1), [...a][2], a.pop()].join(); delete Array.prototype[2]; return seen === 'below,true,below,below,below' && a.length === 2 })()"));
    CHECK(holds("(() => { const l = [1, 2, 3]; delete l[2]; let set = 0; Object.defineProperty(Array.prototype, 2, { set(v) { set = v }, configurable: true }); l[2] = 9; delete Array.prototype[2];"
                " return set === 9 && !(2 in l) && l.length === 3 })()"));
    CHECK(holds("(() => { const l = [1, 2, 3]; delete l[2]; delete l[1]; l[1] = 'b'; l.push('d'); return l.length === 4 && !(2 in l) && l[3] === 'd' && l[1] === 'b' })()"));
    CHECK(holds("(() => { 'use strict'; const l = Object.preventExtensions([1, 2]); delete l[1]; try { l[1] = 3 } catch (e) { return e instanceof TypeError && l.length === 2 && !(1 in l) } })()"));
    CHECK(holds("(() => { 'use strict'; const l = Object.freeze([1, 2]); try { delete l[1] } catch (e) { return e instanceof TypeError && l[1] === 2 } })()"));
    CHECK(holds("(() => { const l = [1, 2, 3]; Object.defineProperty(l, 'length', { writable: false }); try { l.splice(0, 1) } catch (e) { return e instanceof TypeError && l.length === 3 && l[0] === 2 && !(2 in l) } })()"));
    CHECK(holds("(function () { delete arguments[1]; return arguments.length === 2 && !(1 in arguments) && arguments[0] === 1 })(1, 2)"));
    js("delete globalThis.a; delete globalThis.gone; 0");
}

static void numbers_are_those_of_bun(void)
{
    CHECK(holds("String(2 ** 172) === '5.986310706507379e+51' && String(2 ** -662) === '5.225680706521042e-200' && String(-(2 ** 305)) === '-6.518515124270356e+91' && String(2 ** -791) === '7.678447687145631e-239'"));
    CHECK(holds("(() => { for (let i = -1074; i < 1024; i++) if (Number(String(2 ** i)) !== 2 ** i) return false; return true })()"));
    CHECK(holds("(1e21).toString(7) === '5135235413265003022550266' && (3491685e14).toString(36) === '21otgv54lkbw8w' && (-48622190e12).toString(36) === '-a9epjvfyod2ww'"));
    CHECK(holds("(2 ** 1000).toString(16) === '1' + '0'.repeat(250) && (1.5e300).toString(3) === BigInt(1.5e300).toString(3) && Infinity.toString(5) === 'Infinity' && (1e21).toString(10) === '1e+21'"));
    CHECK(holds("(() => { let asked = 0; (1e21).toString({ valueOf() { asked++; return 7 } }); return asked === 1 })()"));
    CHECK(holds("Math.hypot(1, 2, 3) === 3.741657386773941 && Math.hypot(4, 14, 10) === 17.663521732655695 && Math.hypot(3, 4) === 5 && Math.hypot(1, 1, 1, 1) === 2"));
    CHECK(holds("Math.hypot(1, 2, 3, 4, 5) === 7.416198487095663 && Math.hypot() === 0 && Object.is(Math.hypot(-0), 0) && Math.hypot(-3) === 3 && Math.hypot(1e200, 1e200, 1e200) > 1e200"));
    CHECK(holds("Math.hypot(NaN, 1, -Infinity) === Infinity && Number.isNaN(Math.hypot(1, NaN, 2)) && (() => { const seen = []; try { Math.hypot({ valueOf() { seen.push(1); return NaN } }, { valueOf() { throw seen } }) } catch (error) { return error.length === 1 } })()"));
}

static void collect_before_the_next_birth(JSRuntime *runtime, bool is_done)
{
    if (is_done)
        runtime->malloc_gc_threshold = 0;
}

/// Calls `source` with every room from nothing to enough, with a collection at each birth. Whatever it gives has to hold
/// `property`, and once there is room it has to give something.
static int holds_in_every_room(const char *source, const char *property)
{
    JSValue work = JS_Eval(ctx, source, strlen(source), "work.js", JS_EVAL_TYPE_GLOBAL);
    int refused = 0, given = 0;
    size_t threshold = rt->malloc_gc_threshold;
    JS_SetCollectionHook(rt, collect_before_the_next_birth);
    rt->malloc_gc_threshold = 0;
    for (int room = 0; room < 14000; room += room < 3000 ? 7 : 97) {
        JS_SetMemoryLimit(rt, rt->malloc_state.malloc_size + room);
        JSValue result = JS_Call(ctx, work, JS_UNDEFINED, 0, NULL);
        JS_SetMemoryLimit(rt, 0);
        if (JS_IsException(result)) {
            JS_FreeValue(ctx, JS_GetException(ctx));
            refused++;
            continue;
        }
        CHECK(!JS_HasException(ctx));
        JSValue value = JS_GetPropertyStr(ctx, result, property);
        CHECK(!JS_IsUndefined(value) && !JS_IsException(value));
        JS_FreeValue(ctx, value);
        JS_FreeValue(ctx, result);
        given++;
    }
    JS_SetCollectionHook(rt, NULL);
    rt->malloc_gc_threshold = threshold;
    CHECK(given > 0);
    JS_FreeValue(ctx, work);
    return refused;
}

static void no_function_is_given_out_without_its_parts(void)
{
    int refused = holds_in_every_room("(() => function F() {})", "prototype");
    refused += holds_in_every_room("(() => function* G() {})", "prototype");
    refused += holds_in_every_room("(() => async function A() {})", "name");
    CHECK(refused > 0);
}

static void what_is_made_at_first_use_is_made_later_if_there_is_no_room(void)
{
    static const char source[] = "(function F() {})";
    int refused = 0;
    size_t threshold = rt->malloc_gc_threshold;
    JS_SetCollectionHook(rt, collect_before_the_next_birth);
    for (int room = 0; room < 14000; room += room < 3000 ? 7 : 97) {
        JSValue function = JS_Eval(ctx, source, strlen(source), "work.js", JS_EVAL_TYPE_GLOBAL);
        rt->malloc_gc_threshold = 0;
        JS_SetMemoryLimit(rt, rt->malloc_state.malloc_size + room);
        JSValue first = JS_GetPropertyStr(ctx, function, "prototype");
        JS_SetMemoryLimit(rt, 0);
        if (JS_IsException(first)) {
            JS_FreeValue(ctx, JS_GetException(ctx));
            refused++;
        }
        JSValue again = JS_GetPropertyStr(ctx, function, "prototype");
        CHECK(JS_IsObject(again));
        JS_FreeValue(ctx, again);
        JS_FreeValue(ctx, first);
        JS_FreeValue(ctx, function);
    }
    JS_SetCollectionHook(rt, NULL);
    rt->malloc_gc_threshold = threshold;
    CHECK(refused > 0);
}

static void a_symbol_key_of_nothing_names_no_side(void)
{
    js("globalThis.message = f => { try { f() } catch (e) { return e.message } }; globalThis.key = Symbol('k'); globalThis.none = undefined");
    CHECK(holds("[() => { none[key] |= 1 }, () => { none[key] += 1 }, () => { none[key]++ }, () => { --none[key] }, () => { none[key] ||= 1 }, () => { null[key] &= 1 }]"
                ".every(f => message(f) === 'Cannot access property of undefined or null')"));
    CHECK(holds("message(() => { none['a' + 'b'] += 1 }).includes('is not an object') && message(() => { none[key] }).includes('is not an object')"));
    CHECK(holds("message(() => { none[key] = 1 }).includes('is not an object')"));
    js("for (let i = 0; i < 3; i++) globalThis.fromLoop = message(() => { none[key] |= 1 })");
    CHECK(holds("fromLoop === 'Cannot access property of undefined or null'"));
}

static void a_length_that_cannot_be_written_is_not_read(void)
{
    CHECK(holds("[Infinity, -1, 'x', 5].every(length => { const frozen = Object.freeze([1, 2]); frozen.length = length; return frozen.length === 2 && !Reflect.set(frozen, 'length', length) })"));
    CHECK(holds("(() => { 'use strict'; try { Object.freeze([1]).length = -1 } catch (error) { return error instanceof TypeError && error.message === 'Array length is not writable' } })()"));
    CHECK(holds("(() => { try { [].length = -1 } catch (error) { return error instanceof RangeError } })()"));
}

static void an_array_iterator_keeps_its_step_when_length_runs_it(void)
{
    CHECK(holds("(() => { let it, calls = 0; const like = { get length() { if (++calls === 2) while (!it.next().done); return 3 }, 0: 'a', 1: 'b', 2: 'c' };"
                " it = Array.prototype.values.call(like); const seen = [it.next(), it.next(), it.next()];"
                " return seen.map(step => step.value + ' ' + step.done).join() === 'a false,b false,undefined true' })()"));
}

static void lists_are_made_of_own_elements(void)
{
    CHECK(holds("(() => { Object.defineProperty(Array.prototype, 0, { set() {}, configurable: true }); "
                "const made = JSON.stringify(['a\\nb\\n'.match(/\\n/g), Object.groupBy([1, 2], () => 'k').k, Map.groupBy([1], () => 'k').get('k')].map(list => list.length)); "
                "const first = String([ 'a\\nb\\n'.match(/\\n/g)[0] === '\\n', Object.groupBy([1], () => 'k').k[0], Map.groupBy([2], () => 'k').get('k')[0] ]); "
                "delete Array.prototype[0]; return made === '[2,2,1]' && first === 'true,1,2' })()"));
}

/// The first place where the same expression matches with `y` is where a search has to find it. A set in a loop as `(?:x|[])` is no loop over one set.
static void a_search_finds_the_first_place(void)
{
    js("var slow = source => source.replace(/(\\\\[dwsDWS]|\\[[^\\]]*\\]|(?<![\\\\\\]\\[(?a-z{,])[a-zA-Z,.])(?=[*+])/g, '(?:$1|[])');"
       "var same = (source, flags, text) => {"
       "  const fast = new RegExp(source, flags), sticky = new RegExp(slow(source), flags + 'y'); const found = fast.exec(text), seen = [RegExp.lastMatch, RegExp.leftContext];"
       "  let first = null; for (let at = 0; at <= text.length && !first; at++) { if (/[uv]/.test(flags) && at && text.codePointAt(at - 1) > 65535) continue; sticky.lastIndex = at; first = sticky.exec(text); }"
       "  if (JSON.stringify([found, found?.index]) === JSON.stringify([first, first?.index]) && (!found || seen[0] === found[0] && seen[1].length === found.index)) return true;"
       "  throw new Error([source, slow(source), flags, JSON.stringify(text), JSON.stringify([found, found?.index]), JSON.stringify([first, first?.index])].join(' ')); };"
       "var sources = ['a', 'a|b', '(?:let|const|\"[^\"]*\")', '\\\\d+', '[a-z]+[0-9]', '[^,]*,', '([^,]*),([a-z ]+)$', 'a*b', 'a*a', '\\\\w+\\\\b', '\\\\w+\\\\s', '\\\\s+$', '^\\\\s+|\\\\s+$', '.*,', '.*$', '.+\\\\n', '^b', '$', 'x*', '\\\\b[a-z]', '(?=b)', '(?!a)[a-z]',"
       "  '(?<=a)b', '(?<=[a-z]+)1', '(?<!a)[b-z]+', '(a+)+b', '(?:a+,){2,3}', '[a-z]{2,5}1', '[a-z]*?1', '[a-z]+?,', '([a-z]*,)*', '(?:[a-z]*)*1', '\\\\u017f', 'k', '[k-s]+', '\\\\u212a', '[a-k]+K', '[a-j]+K', '\\\\xe9+', '[\\\\xe0-\\\\xff]', '\\\\xb5', '\\\\ud83d', '\\\\ude00', '[^a]', '[^]+', '[]', '(?:)', '(b)\\\\1', '(?<n>a+)b\\\\k<n>', '\\\\S+\\\\s', '[^\\\\s]+[ ]', '[a\\\\n]+$', '[a\\\\n]+^b', '[a ]+\\\\b'];"
       "var texts = ['', 'a', 'b', 'aab', 'one, two1', 'xx \"let\" const', 'a,aa,aaa,b', '  ab  ', 'a\\nb\\n', 'aa\\n\\nbb', 'kKsS', '\\u212a\\u017fks', '\\xe9\\xc9\\xb5\\xff', '\\u039c\\u0178a', '\\u20acaab1', '\\ud83d\\ude00a', '\\ude00\\ud83d', 'a \\u2028b', 'ab '.repeat(6) + '1']; undefined");
#ifdef FORCE_GC_AT_MALLOC
    js("sources = sources.filter((_, i) => i % 7 === 3); undefined");
#endif
    CHECK(holds("sources.every(source => ['', 'i', 'ms', 'iu', 'v'].every(flags => texts.every(text => same(source, flags, text))))"));
    CHECK(holds("['\\\\p{Lu}+', '\\\\u{1f600}+a', '[\\\\u{1f600}-\\\\u{1f64f}]', '[^\\\\u{1f600}]+'].every(source => ['u', 'iu', 'v', 'iv'].every(flags => texts.every(text => same(source, flags, text))))"));
    js("texts = ['\\u4f60\\u597d\\u0431\\u0411x', '\\u0431\\u0432 \\u0411\\u4f60!', '\\uffff\\ufffe\\u4f60', '\\ud83d\\ude00\\ud83d\\ude80\\u4f60a', '\\ude00\\ud83d\\u0431', '\\u212a\\u017f\\u0411\\u0431', '\\u2028\\u3000\\ufeff\\u4f60', '\\u4f60\\u0431'.repeat(9) + '1']; undefined");
    CHECK(holds("['[\\\\p{L}]+', '[^\\\\p{L}]+', '[\\\\p{L}\\\\p{N}_]+$', '[\\\\p{Lu}]+x', '((\\\\p{Lu})x)', '[\\\\p{Script=Han}]*\\\\s', '[\\\\p{Emoji_Presentation}]+', '[\\\\u{ffff}-\\\\u{1f600}]+', '[^\\\\u{10000}-\\\\u{10ffff}]*a']"
                ".every(source => ['u', 'iu', 'v', 'mu'].every(flags => texts.every(text => same(source, flags, text))))"));
    CHECK(holds("['[\\\\ufff0-\\\\uffff]+', '[^\\\\ufff0-\\\\uffff]+', '[\\\\ufff0-\\\\ufffe]+', '[a\\\\u0410-\\\\u042f\\\\u4e00-\\\\u9fff]+', '\\\\u0411+', '(\\\\u0411)x', '[\\\\S]+$', '[.]+', '[\\\\ud800-\\\\udbff]+']"
                ".every(source => ['', 'i', 'u', 'iu', 's'].every(flags => texts.every(text => same(source, flags, text))))"));
    CHECK(holds("(() => { const long = '\\u4f60\\u0431'.repeat(12000); return /[\\u0400-\\u9fff]+/.exec(long)[0].length === 24000 && /[\\u0100-\\u03ff]/.exec(long + '\\u0101').index === 24000 && /\\p{L}+$/u.test(long); })()"));
    CHECK(holds("(() => { const rx = /a|\\ud83d\\ude00/gu, text = '\\ud83d\\ude00xa'; rx.lastIndex = 1; const got = rx.exec(text); return got.index === 0 && got[0].length === 2; })()"));
    CHECK(holds("['\\n', '\\r', '\\u2028', '\\u2029'].every(end => { const found = new RegExp('[' + end + ']*$', 'm').exec(end.repeat(3) + 'b'); return found.index === 0 && found[0].length === 2; })"));
    js("delete globalThis.same; delete globalThis.slow; delete globalThis.sources; delete globalThis.texts");
}

static int program_begins_with(const char *expression)
{
    LkValue rx = js(expression);
    return str8(JS_VALUE_GET_OBJ(lk_decode(rx))->u.regexp.bytecode)[9];
}

/// How many maps of letters stand behind the program. Each has 41 bytes, that of the first letters is the last.
static int maps_of(const char *expression)
{
    LkValue rx = js(expression);
    const uint8_t *code = str8(JS_VALUE_GET_OBJ(lk_decode(rx))->u.regexp.bytecode);
    uint32_t length = code[5] | code[6] << 8, maps = 0;
    while (length > 41 * maps + 41 && code[9 + length - 41 * maps - 41] == 47)
        maps++;
    return maps;
}

/// Which expressions are searched by their first letter, and which loops leave no places to come back to.
static void which_expressions_are_shortened(void)
{
    enum { USUAL = 14, SEARCH = 45 };
    static const struct { const char *expression; int begins; bool eats; } cases[] = {
        { "/ab/i", SEARCH, false }, { "/a|b/", SEARCH, false }, { "/(?=a)b/", SEARCH, false }, { "/(?<=a)b/", SEARCH, false }, { "/a*b/", SEARCH, true }, { "/a*/", USUAL, true }, { "/(?:)/", USUAL, false }, { "/$/", USUAL, false },
        { "/[^]/", USUAL, false }, { "/[^,]*,/", USUAL, true }, { "/(a)\\1/", SEARCH, false }, { "/a*?b/", SEARCH, false }, { "/[a-z]*z/", SEARCH, false }, { "/[a-y]*z/", SEARCH, true }, { "/[a-y]*Z/i", SEARCH, true }, { "/[a-z]*Z/i", SEARCH, false },
        { "/\\w*\\b/", USUAL, false }, { "/a*$/", USUAL, true }, { "/[a\\n]*$/", USUAL, true }, { "/[a\\n]*$/m", USUAL, false }, { "/[a\\u2028]*$/m", USUAL, false }, { "/[a\\u2029]*$/m", USUAL, false }, { "/[a\\r]*$/m", USUAL, false }, { "/b[a-z]*(?=1)/", SEARCH, false }, { "/(?:a*b?)*c/", SEARCH, false }, { "/(?<=a*)c/", SEARCH, false }, { "/a+,/", SEARCH, true }, { "/\\S+\\s/", SEARCH, true }, { "/.*$/m", USUAL, true },
        { "/[a-y]*Z/iu", SEARCH, true }, { "/[a-j]+K/iu", SEARCH, true }, { "/[a-k]+\\u212a/iu", SEARCH, false },
    };
    for (size_t i = 0; i < countof(cases); i++) {
        CHECK(program_begins_with(cases[i].expression) == cases[i].begins);
        CHECK(maps_of(cases[i].expression) == (cases[i].begins == SEARCH) + cases[i].eats);
    }
}

/// The numbers of groups have two bytes: the walk over the program must not step into the middle of a reference, and a match has to know the last group.
static void expressions_with_many_groups_are_shortened(void)
{
    static const int counts[] = { 1, 2, 254, 255, 256, 257, 300, 1000 };
    js("var many = (n, middle, flags) => new RegExp('(x)?'.repeat(n - 1) + '(b)' + middle, flags); undefined");
    for (size_t i = 0; i < countof(counts); i++) {
        char expression[200];
        int n = counts[i];
        snprintf(expression, sizeof(expression), "(() => { const m = many(%d, '\\\\%d[a-y]*z').exec('..bbaaz'); return m.index === 2 && m[0] === 'bbaaz' && m[%d] === 'b' && m.length === %d; })()", n, n, n, n + 1);
        CHECK(holds(expression));
        snprintf(expression, sizeof(expression), "many(%d, '\\\\%d[a-y]*z')", n, n);
        CHECK(maps_of(expression) == (n < 40 ? 2 : 1));
        snprintf(expression, sizeof(expression), "(() => { const m = many(%d, '(?:(c)|a)*[^,]*,').exec('bcaz,'); return m[0] === 'bcaz,' && m[%d] === 'b' && m[%d] === undefined; })()", n, n, n + 1);
        CHECK(holds(expression));
    }
    CHECK(maps_of("/(?<n>a)|(?<n>b)\\k<n>[c-y]*z/") == 2 && maps_of("/(a)\\1[b-y]*z/i") == 2 && maps_of("/(?<=\\1(a))[b-y]*z/") == 2);
    js("delete globalThis.many");
}

/// Skipped and eaten letters count like steps: a long text is asked about at least as often as one letter in ten thousand.
static void long_searches_can_be_stopped(void)
{
    static const char *const calls[] = { "/c|d/.test(long)", "/content-type/i.test(long)", "/[^,]*,/y.test(long)", "/[ab]+c/y.test(long)", "/c|d/.test(wide)", "/[ab]*c/y.test(wide)", "/[AB]*c/iy.test(long)" };
    js("var long = 'ab'.repeat(200000), wide = long + '\\u20ac'; undefined");
    JS_SetInterruptHandler(rt, count_polls, NULL);
    for (size_t i = 0; i < countof(calls); i++) {
        ctx->interrupt_counter = 1000000;
        stop_at = -1;
        polls = 0;
        JSValue all = JS_Eval(ctx, calls[i], strlen(calls[i]), "stop.js", JS_EVAL_TYPE_GLOBAL);
        CHECK(JS_VALUE_GET_TAG(all) == JS_TAG_BOOL && !JS_VALUE_GET_BOOL(all) && polls >= 39);
        ctx->interrupt_counter = 1000000;
        stop_at = 3;
        polls = 0;
        JSValue stopped = JS_Eval(ctx, calls[i], strlen(calls[i]), "stop.js", JS_EVAL_TYPE_GLOBAL);
        CHECK(JS_IsException(stopped) && polls == 3);
        JSValue error = JS_GetException(ctx);
        CHECK(JS_IsUncatchableError(error));
        JS_FreeValue(ctx, error);
    }
    static const char *const none[] = { "/[\\u4e00-\\u9fff]/.test(long)", "/\\p{Script=Han}+x/u.test(long)", "/(\\u0431)/i.test(long)", "/[\\u4e00-\\u9fff]|\\u20ac/.test(long)" };
    for (size_t i = 0; i < countof(none); i++) {
        ctx->interrupt_counter = 1000000;
        stop_at = -1;
        polls = 0;
        JSValue all = JS_Eval(ctx, none[i], strlen(none[i]), "none.js", JS_EVAL_TYPE_GLOBAL);
        CHECK(JS_VALUE_GET_TAG(all) == JS_TAG_BOOL && !JS_VALUE_GET_BOOL(all) && polls == 0);
    }
    JS_SetInterruptHandler(rt, NULL, NULL);
    js("delete globalThis.long; delete globalThis.wide");
}

/// The letters that fold into each other below 256 are written down in the search of an expression without the tables of cases. Here each letter is asked for each
/// other one, alone, left out and as the first of a range, and the tables say what is right.
static void a_search_knows_both_cases_of_each_letter(void)
{
    static const char *const forms[] = { "[\\x%02x\\x01]", "[^\\x%02x]", "[\\x%02x\\u0100]", "[\\x%02x-\\u0101]+$" };
    int wrong = 0;
    for (int flags = LRE_FLAG_IGNORECASE; flags <= (LRE_FLAG_IGNORECASE | LRE_FLAG_UNICODE); flags += LRE_FLAG_UNICODE) {
        for (int form = 0; form < countof(forms); form++) {
            for (uint32_t letter = 0; letter < 256; letter++) {
                char source[32], error[64];
                int size;
                snprintf(source, sizeof(source), forms[form], letter);
                uint8_t *code = lre_compile(&size, error, sizeof(error), source, strlen(source), flags, ctx);
                CHECK(code != NULL);
                bool takes[0x103] = { false };
                for (uint32_t other = form == 3 ? letter : 0; other < (form == 3 ? 0x102 : 0x103); other++)
                    if (form == 3 || other == letter || (form == 0 && other == 1) || (form == 2 && other == 0x100))
                        takes[other] = true;
                for (uint32_t c = 0; code && c < 256; c++) {
                    uint8_t text = c, *capture[8];
                    bool right = false;
                    for (uint32_t other = 0; other < countof(takes) && !right; other++)
                        right = takes[other] && lre_canonicalize(other, flags & LRE_FLAG_UNICODE) == lre_canonicalize(c, flags & LRE_FLAG_UNICODE);
                    wrong += (lre_exec(capture, code, &text, 0, 1, 0, ctx) == 1) != (form == 1 ? !right : right);
                }
                js_free(ctx, code);
            }
        }
    }
    CHECK(wrong == 0);
}

static int refuses_to_end_extensions(JSContext *context, JSValueConst object)
{
    return false;
}

static void a_class_can_refuse_to_end_extensions(void)
{
    static const JSClassExoticMethods refuses = { .prevent_extensions = refuses_to_end_extensions };
    JSClassID id = 0;
    JS_NewClassID(JS_GetRuntime(ctx), &id);
    JSClassDef definition = { .class_name = "Refusing", .exotic = (JSClassExoticMethods *)&refuses };
    CHECK(JS_NewClass(JS_GetRuntime(ctx), id, &definition) == 0);
    give("refusing", lk_own(ctx, JS_NewObjectClass(ctx, id)));
    CHECK(holds("Reflect.preventExtensions(refusing) === false && Object.isExtensible(refusing)"));
    CHECK(holds("[Object.freeze, Object.seal, Object.preventExtensions].every(f => { try { f(refusing); return false } catch (e) { return e instanceof TypeError } })"));
    CHECK(holds("refusing.a = 1, refusing.a === 1"));
    js("refusing = undefined");
}

/// A write that the target of a proxy or its `defineProperty` refuses: strict code gets an error, sloppy code hears nothing, and `Reflect.set` says false.
static void a_refused_write_through_a_proxy_is_heard(void)
{
    static const char *const refusing[] = {
        "new Proxy(Object.seal([0, 1, 2]), {})", "new Proxy(new Proxy(Object.seal([0, 1, 2]), {}), {})", "new Proxy([0, 1, 2], { defineProperty: () => false })",
        "new Proxy(Object.preventExtensions([0, 1, 2]), { defineProperty: Reflect.defineProperty })", "new Proxy(Object.seal([0, 1, 2]), { set: Reflect.set })",
    };
    js("globalThis.strictly = (o, k, v) => { 'use strict'; try { o[k] = v; return 'silent' } catch (e) { return e.name } }; globalThis.named = o => { 'use strict'; try { o.length = 1; return 'silent' } catch (e) { return e.name } };"
        "globalThis.sloppily = Function('o', 'k', 'v', 'try { o[k] = v; return `silent` } catch (e) { return e.name }'); undefined");
    for (size_t i = 0; i < countof(refusing); i++) {
        char text[700];
        const char *name = i == 3 ? "7" : "'length'";
        snprintf(text, sizeof(text), "(() => { for (let i = 0; i < 60; i++) { const o = %s; if (strictly(o, %s, 1) !== 'TypeError' || sloppily(o, %s, 1) !== 'silent' || Reflect.set(o, %s, 1) !== false || o.length !== 3) return false } return true })()", refusing[i], name, name, name);
        CHECK(holds(text));
        snprintf(text, sizeof(text), "(() => { for (let i = 0; i < 60; i++) if (named(%s) !== '%s') return false; return true })()", refusing[i], i == 3 ? "silent" : "TypeError");
        CHECK(holds(text));
    }
    CHECK(holds("(() => { const o = new Proxy([0, 1, 2], {}), p = new Proxy([0], { defineProperty: Reflect.defineProperty }); return strictly(o, 'length', 1) === 'silent' && o.length === 1 && strictly(p, 4, 9) === 'silent' && p.length === 5 && Reflect.set(p, 0, 7) && p[0] === 7 })()"));
    CHECK(holds("(() => { const below = { set() { return false } }, o = Object.create(new Proxy({}, below)); return strictly(o, 'a', 1) === 'TypeError' && sloppily(o, 'a', 1) === 'silent' && !('a' in o) })()"));
    js("for (const name of ['strictly', 'named', 'sloppily']) delete globalThis[name]; 0");
}

/// Finds names for a class of eleven properties, so that the layouts after some of them lie in one place of those that were seen, here and now: the numbers of the
/// hash are others in each runtime. A name that nobody holds gives its number to the next one, so all that were tried are held. The names are made anew at each
/// write, because machine code remembers the way for a name that it knows, and holds it. With `empty` the empty layout is one of them. The class has to get its
/// room all the same, which its tenth property asks for.
static void steps_that_share_a_place(const char *steps, bool empty)
{
    enum { PROPERTIES = 11 };
    js("globalThis.Shared = class { constructor(of) { for (let i = 0; i < of.length; i++) this['p' + of[i]] = i } }; globalThis.numbers = []; undefined");
    JSObject *proto = JS_VALUE_GET_OBJ(lk_decode(js("Shared.prototype")));
    uint32_t hash = shape_initial_hash(proto), place = hash % JS_KEPT_SHAPES;
    bool has_place = empty;
    int tried = 0;
    JSAtom held[1 << 15];
    for (int step = 0; step < PROPERTIES; step++) {
        bool shares = strchr(steps, 'a' + step) != NULL;
        for (;;) {
            char name[24];
            assert(tried < (int)countof(held));
            snprintf(name, sizeof(name), "p%d", tried);
            JSAtom atom = held[tried++] = JS_NewAtom(ctx, name);
            uint32_t seen = shape_hash(rt, hash, atom, JS_PROP_C_W_E);
            if (shares && !has_place)
                place = seen % JS_KEPT_SHAPES, has_place = true;
            if (has_place && (shares ? seen % JS_KEPT_SHAPES != place : seen % (JS_KEPT_SHAPES / 2) == place % (JS_KEPT_SHAPES / 2)))
                continue;
            hash = seen;
            snprintf(name, sizeof(name), "numbers.push(%d)", tried - 1);
            js(name);
            break;
        }
    }
    js("for (let i = 0; i < 2000; i++) globalThis.last = new Shared(numbers); globalThis.other = new Shared(numbers); undefined");
    const JSShape *first = find_hashed_shape_proto(rt, proto, false);
#ifdef FORCE_GC_AT_MALLOC
    CHECK(first == NULL);
#else
    CHECK(first && first->room == 13);
#endif
    CHECK(JS_VALUE_GET_OBJ(lk_decode(js("last")))->shape == JS_VALUE_GET_OBJ(lk_decode(js("other")))->shape);
    CHECK(holds("Object.keys(last).join() === numbers.map(n => 'p' + n).join() && last['p' + numbers[10]] === 10"));
    js("for (const name of ['Shared', 'numbers', 'last', 'other']) delete globalThis[name]; 0");
    while (tried)
        JS_FreeAtom(ctx, held[--tried]);
}

static void layouts_that_share_a_place_do_not_keep_each_other_out(void)
{
    bool kept = rt->keeps_shapes;
    rt->keeps_shapes = true;
    steps_that_share_a_place("ej", false);
    steps_that_share_a_place("cej", false);
    steps_that_share_a_place("cegj", false);
    steps_that_share_a_place("bcegj", false);
    steps_that_share_a_place("j", true);
    steps_that_share_a_place("fj", true);
    rt->keeps_shapes = kept;
}

/// The next new name gets the number of one that nobody holds any more, and with it the hash of the layout. An object with names of its own is not one that comes
/// again for that, nor is what follows behind such a name.
static void what_comes_once_is_not_kept(void)
{
    bool kept = rt->keeps_shapes;
    rt->keeps_shapes = true;
    js("globalThis.comesOnce = (from, to) => { for (let i = from; i < to; i++) { const o = {}; o['once' + i] = i; o.last = i } }; comesOnce(0, 100); undefined");
    uint32_t before = rt->kept_shape_index;
    js("comesOnce(100, 3000); undefined");
    CHECK(rt->kept_shape_index - before <= 60);
    js("for (let i = 0; i < 100; i++) { const o = {}; for (let k = 0; k < 30; k++) o['once' + i + '_' + k] = k } undefined");
    CHECK(rt->kept_shape_index - before <= 60);
    before = rt->kept_shape_index;
    js("globalThis.comesTwice = i => { const o = {}; o['twice' + i] = i }; for (let i = 0; i < 100; i++) { comesTwice(i); comesTwice(i) } undefined");
    CHECK(rt->kept_shape_index - before >= 100);
    js("delete globalThis.comesOnce; delete globalThis.comesTwice; 0");
    rt->keeps_shapes = kept;
}

/// Every room from nothing to enough: a text is refused for want of memory and for nothing else, or its function gives the right answer. An error may have no words left. The sanitizers see whether the
/// code is read or written behind the place where it ended.
static void a_text_is_read_with_too_little_memory(void)
{
    static const char *const texts[] = {
        "let a = 1; { let a = 2; (() => a)() } return a",
        "let [a = 1, { b: [c] = [2], ...d } = {}, ...e] = [undefined, undefined, 3]; return a + c + e[0]",
        "class A { #p = 1; #m() { return this.#p } ['x' + 1] = 2; static s = 3; m() { return #p in this ? this.#m() + this.x1 + A.s : 0 } } return new A().m()",
        "let r = 0; switch (r) { case 1: r += 1; break; default: r += 5; case 2: r += 1; break; case 3: r = 9 } return r",
        "let r = 0; a: for (let i = 0; i < 3; i++) { const f = () => i; for (const k in { x: 1, y: 2 }) { if (i == 1) continue a; if (k == 'y') break; r += f() + 2 } } return r + 0",
        "try { try { null.x } finally { 1 } } catch ({ name }) { return name.length - 3 } finally { 2 }",
        "return ((s, ...v) => s.raw.length + s.length + v.length + 1)`q${1}w` ",
        "return /(?<n>a+?)|[^b-d]{2,3}(?<=x)/u.exec('zaa').index + 5 + /(((x))*\\3)+/.test('a')",
        "const o = { a: { b: [() => 6] }, get g() { return super.x }, async *h() { yield* [1]; for await (const x of []) x } }; return o?.a?.['b']?.[0]?.() + (o.z?.y.x ?? 0)",
        "let r = 0; for (let i = 0; i < 2; i++) { if (i) { r += 1; continue } r += 2; switch (r) { case 0: r = 5; break; default: r += 3 } } do { if (r > 100) break; r++; r-- } while (0); return r",
        "var a,b,c,d,e,f,g,h,i,j,k,l,m,n,o,p,q,r,s,t,u,v,w,x,y,z; return eval('1')",
        "var a,b,c,d,e,f,g,h,i,j,k,l,m,n,o,p,q,r,s,t,u,v,w,x,y,z,A,B,C,D,E,F,G,H,I,J,K,L,M,N,O,P,Q,R,S,T,U,V,W,X,Y,Z,_; return eval('1')",
    };
    static const int answers[] = { 1, 6, 6, 6, 6, 6, 6, 7, 6, 6, 1, 1 };
    JSValue make = JS_Eval(ctx, "Function", 8, "make.js", JS_EVAL_TYPE_GLOBAL);
    for (size_t i = 0; i < countof(texts); i++) {
        JSValue text = JS_NewString(ctx, texts[i]);
        int made = 0, refused = 0;
        for (int room = 0; room < 60000 && made < 4; room += 16) {
            JS_SetMemoryLimit(rt, rt->malloc_state.malloc_size + room);
            JSValue function = JS_Call(ctx, make, JS_UNDEFINED, 1, vc(&text));
            JS_SetMemoryLimit(rt, 0);
            if (JS_IsException(function)) {
                JSValue error = JS_GetException(ctx);
                const char *said = JS_ToCString(ctx, error);
                CHECK(JS_IsNull(error) || (said && (strstr(said, "memory") || !strcmp(said, "RangeError"))));
                JS_FreeCString(ctx, said);
                JS_FreeValue(ctx, error);
                refused++;
                made = 0;
                continue;
            }
            CHECK(!JS_HasException(ctx));
            JSValue answer = JS_Call(ctx, function, JS_UNDEFINED, 0, NULL);
            CHECK(JS_VALUE_GET_TAG(answer) == JS_TAG_INT && JS_VALUE_GET_INT(answer) == answers[i]);
            JS_FreeValue(ctx, answer);
            JS_FreeValue(ctx, function);
            made++;
        }
        CHECK(made == 4 && refused > 20);
        JS_FreeValue(ctx, text);
    }
    JS_FreeValue(ctx, make);
}

/// The same for the text of a direct `eval`, which is read when the function that holds it is called.
static void an_eval_is_read_with_too_little_memory(void)
{
    JSValue function = JS_Eval(ctx, "(function () { let t = ''; for (let i = 0; i < 300; i++) t += 'var v' + i + ';'; return function (s) { return eval(t + '1') } })()", 130, "make.js", JS_EVAL_TYPE_GLOBAL);
    int made = 0, refused = 0;
    for (int room = 0; room < 400000 && made < 4; room += 64) {
        JS_SetMemoryLimit(rt, rt->malloc_state.malloc_size + room);
        JSValue answer = JS_Call(ctx, function, JS_UNDEFINED, 0, NULL);
        JS_SetMemoryLimit(rt, 0);
        if (JS_IsException(answer)) {
            JSValue error = JS_GetException(ctx);
            const char *said = JS_ToCString(ctx, error);
            CHECK(JS_IsNull(error) || (said && (strstr(said, "memory") || !strcmp(said, "RangeError"))));
            JS_FreeCString(ctx, said);
            JS_FreeValue(ctx, error);
            refused++;
            made = 0;
            continue;
        }
        CHECK(!JS_HasException(ctx));
        CHECK(JS_VALUE_GET_TAG(answer) == JS_TAG_INT && JS_VALUE_GET_INT(answer) == 1);
        JS_FreeValue(ctx, answer);
        made++;
    }
    CHECK(made == 4 && refused > 20);
    JS_FreeValue(ctx, function);
}

static int stop_at_once(JSContext *context, void *opaque)
{
    ++*(int *)opaque;
    return 1;
}

static int objects_there(void)
{
    struct list_head *el;
    int count = 0;
    JS_RunGC(rt);
    list_for_each(el, &rt->gc_obj_list)
        count++;
    return count;
}

/// Three built-in functions are written in JavaScript and made when they are read for the first time. Whether that is stopped at one of its questions or finds
/// no room, it ends in an error, a stop stays one that nobody can catch, and the realm can go.
static void a_builtin_that_is_not_finished_leaves_nothing(void)
{
    static const char *const reads[] = { "Array.fromAsync", "Iterator.zip", "Iterator.zipKeyed" };
    for (size_t i = 0; i < countof(reads); i++) {
        int stops = 0, refused = 0, finished = 0, before = objects_there();
        for (int step = 1; step < 300 && finished < 3; step++) {
            bool is_stopped = step < 12;
            int stops_before = stops;
            JSContext *realm = JS_NewContext(rt);
            JSValue read = JS_Eval(realm, reads[i], strlen(reads[i]), "read.js", JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY);
            if (is_stopped) {
                JS_SetInterruptHandler(rt, stop_at_once, &stops);
                realm->interrupt_counter = step;
            } else {
                JS_SetMemoryLimit(rt, rt->malloc_state.malloc_size + (step - 12) * 64);
            }
            JSValue result = JS_EvalFunction(realm, read);
            JS_SetInterruptHandler(rt, NULL, NULL);
            JS_SetMemoryLimit(rt, 0);
            if (JS_IsException(result)) {
                JSValue error = JS_GetException(realm);
                CHECK(!is_stopped || (stops == stops_before + 1 && JS_IsUncatchableError(error)));
                JS_FreeValue(realm, error);
                refused += !is_stopped;
            } else {
                CHECK(stops == stops_before);
                finished += !is_stopped && !JS_HasException(realm) && JS_IsFunction(realm, result);
                JS_FreeValue(realm, JS_GetException(realm));
            }
            JS_FreeValue(realm, result);
            JS_FreeContext(realm);
        }
        CHECK(stops > 1 && refused > 5 && finished == 3);
        CHECK(objects_there() == before);
    }
}

/// A list of a class of its own begins with the empty shape of its prototype. When another object has that shape too, `length` needs a new one. Without room for it
/// there is no list.
static void a_list_without_room_for_its_length_is_none(void)
{
    static const char *const works[] = {
        "(() => { class Mine extends Array { } const other = Object.create(Mine.prototype); return new Mine(1, 2, 3).length })",
        "(() => { class Mine extends Array { } const other = Object.create(Mine.prototype); return Mine.from([1, 2, 3]).length })",
        "(() => { class Mine extends Array { } const list = new Mine(1, 2, 3), other = Object.create(Mine.prototype); return list.map(x => x).length })",
        "(() => { const F = function () { }, other = Object.create(F.prototype = { a: 1 }); return [].push.call(Reflect.construct(Array, [], F), 1, 2, 3) })",
    };
    for (size_t i = 0; i < countof(works); i++) {
        JSValue work = JS_Eval(ctx, works[i], strlen(works[i]), "work.js", JS_EVAL_TYPE_GLOBAL);
        CHECK(JS_IsFunction(ctx, work));
        JS_FreeValue(ctx, JS_Call(ctx, work, JS_UNDEFINED, 0, NULL));
        int before = objects_there(), refused = 0, given = 0;
        for (int room = 0; room < 40000 && given < 3; room += 8) {
            JS_SetMemoryLimit(rt, rt->malloc_state.malloc_size + room);
            JSValue result = JS_Call(ctx, work, JS_UNDEFINED, 0, NULL);
            JS_SetMemoryLimit(rt, 0);
            if (JS_IsException(result)) {
                JS_FreeValue(ctx, JS_GetException(ctx));
                refused++;
                given = 0;
            } else {
                given += JS_VALUE_GET_TAG(result) == JS_TAG_INT && JS_VALUE_GET_INT(result) == 3;
                JS_FreeValue(ctx, JS_GetException(ctx));
                JS_FreeValue(ctx, result);
            }
        }
        CHECK(given == 3 && refused > 5);
        CHECK(objects_there() == before);
        JS_FreeValue(ctx, work);
    }
}

static void names_what_a_literal_lacks(void)
{
    js("globalThis.toldOf = text => { try { new Function(text); return 'no error' } catch (error) { return error.message } }");
    js("globalThis.lackingComma = \". Expected either a closing ']' or a ',' following an array element.\"");
    CHECK(holds("[0, 5, 31, 32, 33, 40, 1000].every(count => toldOf(`[${'7,'.repeat(count)}1 2]`) === `Unexpected number '2'${lackingComma}`)"));
    CHECK(holds("toldOf('[...a, 1 2]') === `Unexpected number '2'${lackingComma}` && toldOf('[1,2)') === `Unexpected token ')'${lackingComma}`"));
    CHECK(holds("[33, 40].every(count => new Function(`return [${'7,'.repeat(count)}]`)().length === count"
                " && new Function(`return [${'7,'.repeat(count)},,]`)().length === count + 2)"));
    CHECK(holds("toldOf('({ a: 1 b: 2 })') === \"Unexpected identifier 'b'. Expected '}' to end an object literal.\""));
    CHECK(holds("['3in []', '3a', '1_'].every(text => toldOf(text) === 'No identifiers allowed directly after numeric literal')"));
    CHECK(holds("toldOf('0x') === \"No hexadecimal digits after '0x'\" && toldOf('[1] = 1') === 'Invalid destructuring assignment target.'"));
    CHECK(holds("toldOf('1++') === 'Postfix ++ operator applied to value that is not a reference.'"
                " && toldOf('--1') === 'Prefix -- operator applied to value that is not a reference.'"));
    CHECK(holds("toldOf('\"use strict\"; eval++') === \"Cannot modify 'eval' in strict mode.\""));
}

/// Whether the sums of the runtime are what the buffers of the heap say, asked one by one.
static bool sums_of_the_buffers_are_right(void)
{
    size_t bytes = 0, foreign = 0;
    struct list_head *el;
    list_for_each(el, &rt->gc_obj_list) {
        JSGCObjectHeader *header = list_entry(el, JSGCObjectHeader, link);
        JSObject *object = (JSObject *)header;
        if (JS_GC_TYPE(header) == JS_GC_OBJ_TYPE_JS_OBJECT && (object->class_id == JS_CLASS_ARRAY_BUFFER || object->class_id == JS_CLASS_SHARED_ARRAY_BUFFER) && object->u.array_buffer) {
            const JSArrayBuffer *buffer = object->u.array_buffer;
            bytes += buffer->byte_length;
            if (buffer->realloc_func != js_array_buffer_realloc || (buffer->shared && rt->sab_funcs.sab_alloc))
                foreign += buffer->byte_length;
        }
    }
    return bytes - foreign == rt->buffer_bytes[0] && foreign == rt->buffer_bytes[1];
}

static void *resize_foreign(JSRuntime *of, void *opaque, void *data, size_t size)
{
    ++*(int *)opaque;
    if (size)
        return realloc(data, size);
    free(data);
    return NULL;
}

/// The sums that the runtime keeps are what a walk through the heap finds, whatever happens to a buffer, and also if there is no memory in the middle of it.
static void the_sum_of_the_buffers_is_right(void)
{
    static const char source[] =
        "(() => { const kept = Array.from({ length: 24 }), last = (b, n) => b.byteLength ? n % b.byteLength : 0; return ["
        "(i, n) => { kept[i] = new ArrayBuffer(n); }, (i, n) => { kept[i] = new ArrayBuffer(n, { maxByteLength: 2 * n }); }, (i, n) => { kept[i] = new SharedArrayBuffer(n); },"
        "(i, n) => { kept[i] = new SharedArrayBuffer(n, { maxByteLength: 3 * n }); }, (i, n) => { kept[i] = new Uint8Array(n).buffer; }, (i, n) => { kept[i] = new Float64Array(n % 64).buffer; },"
        "(i, n) => { kept[i]?.resize(n); }, (i, n) => { kept[i]?.grow(n); }, (i, n) => { kept[i] = kept[i]?.transfer(); }, (i, n) => { kept[i]?.transfer(n); }, (i, n) => { kept[i] = kept[i]?.transferToFixedLength(n); },"
        "(i, n) => { kept[i] = kept[i]?.transferToImmutable?.(n); }, (i, n) => { kept[(i + 1) % 24] = kept[i]?.slice(last(kept[i], n)); }, (i, n) => { kept[i] = undefined; },"
        "(i, n) => { const ring = { buffer: kept[i], view: kept[i] && new Uint8Array(kept[i]) }; ring.ring = ring; kept[i] = undefined; }, (i, n) => { kept[i]?.transfer({ valueOf() { kept[i]?.resize?.(1); return n; } }); },"
        "(i, n) => { new ArrayBuffer(2 ** 40); }, (i, n) => { new Uint8Array({ length: n % 100, 0: 1 }); }, (i, n) => { Uint8Array.from([1, 2, 3]).subarray(1); }, (i, n) => kept[i], (i, n) => kept[i]"
        "]; })()";
    JSValue steps = JS_Eval(ctx, source, strlen(source), "buffers.js", JS_EVAL_TYPE_GLOBAL), foreign = JS_NewObject(ctx);
    uint32_t seed = 7, count = 0;
    int wrong = 0, refused = 0, freed = 0;
    JS_FreeValue(ctx, js_dup(steps));
    JSValue length = JS_GetPropertyStr(ctx, steps, "length");
    count = JS_VALUE_GET_INT(length);
    CHECK(count == 21 && sums_of_the_buffers_are_right());
    for (int turn = 0; turn < 20000; turn++) {
        uint32_t kind, room;
        seed = seed * 1103515245 + 12345;
        kind = (seed >> 16) % count;
        JSValue step = JS_GetPropertyUint32(ctx, steps, kind);
        JSValue arguments[] = { JS_NewInt32(ctx, (seed >> 8) % 24), JS_NewInt32(ctx, (seed >> 13) % 5000) };
        room = (seed >> 5) % 4 ? 0 : (seed >> 9) % 700;
        if (room)
            JS_SetMemoryLimit(rt, rt->malloc_state.malloc_size + room);
        JSValue r = JS_Call(ctx, step, JS_UNDEFINED, 2, vc(arguments));
        JS_SetMemoryLimit(rt, 0);
        if (JS_IsException(r)) {
            JS_FreeValue(ctx, JS_GetException(ctx));
            refused++;
        } else if (kind == count - 1 && JS_IsObject(r)) {
            JS_DetachArrayBuffer(ctx, r);
        } else if (kind == count - 2) {
            uint8_t *data = calloc(1, 300);
            uint64_t most = 600;
            JSValue made = turn & 1 ? JS_NewArrayBuffer(ctx, data, 300, 0, resize_foreign, &freed, false) : js_array_buffer_constructor3(ctx, JS_UNDEFINED, 300, &most, JS_CLASS_ARRAY_BUFFER, data, resize_foreign, &freed, false);
            JS_SetPropertyUint32(ctx, foreign, turn % 9, made);
        }
        JS_FreeValue(ctx, r);
        JS_FreeValue(ctx, step);
        if (turn % 1000 == 999)
            JS_RunGC(rt);
        wrong += !sums_of_the_buffers_are_right();
    }
    CHECK(!wrong && refused > 1000 && freed > 100);
    JS_FreeValue(ctx, foreign);
    JS_FreeValue(ctx, steps);
    JS_RunGC(rt);
    CHECK(sums_of_the_buffers_are_right());
}

/// The value that only a weak key held can hold the last reference to a `WeakRef` or a registry that knows that key.
static void a_weak_ref_that_dies_with_its_target(void)
{
    js("globalThis.kept = new WeakMap(); globalThis.key = Symbol(); kept.set(key, new WeakRef(key)); undefined");
    js("key = 0; undefined");
    js("key = Symbol(); kept.set(key, { inner: [new WeakRef(key), new WeakRef(key)] }); key = 0; undefined");
    js("globalThis.told = 0; key = Symbol(); (() => { const registry = new FinalizationRegistry(() => told++); registry.register(key, 1); kept.set(key, [registry, new WeakRef(key)]) })(); key = 0; undefined");
    js("globalThis.outer = new WeakRef(globalThis.key = Symbol()); kept.set(key, outer); key = 0; undefined");
    CHECK(holds("outer.deref() === undefined"));
    jobs();
    collect();
    CHECK(holds("told === 1"));
    js("delete globalThis.kept; delete globalThis.key; delete globalThis.told; delete globalThis.outer");
}

RUN_TESTS({ "names what a literal lacks", names_what_a_literal_lacks },
    { "the sum of the buffers is right", the_sum_of_the_buffers_is_right },
    { "prepare", prepare },
    { "rules of a class end with the class", rules_of_a_class_end_with_the_class },
    { "a registry does not hold its tokens", a_registry_does_not_hold_its_tokens },
    { "a weak ref that dies with its target", a_weak_ref_that_dies_with_its_target },
    { "entries are found by a living token", entries_are_found_by_a_living_token },
    { "a dead token is never found again", a_dead_token_is_never_found_again },
    { "a registry that dies before its tokens", a_registry_that_dies_before_its_tokens },
    { "a cleanup uses the token again", a_cleanup_uses_the_token_again },
    { "an entry without memory", an_entry_without_memory },
    { "entries that are left at the end", entries_that_are_left_at_the_end },
    { "groups that take part together have different names", groups_that_take_part_together_have_different_names },
    { "a symbol key of nothing names no side", a_symbol_key_of_nothing_names_no_side },
    { "no function is given out without its parts", no_function_is_given_out_without_its_parts },
    { "what is made at first use is made later if there is no room", what_is_made_at_first_use_is_made_later_if_there_is_no_room },
    { "local time is right around a change", local_time_is_right_around_a_change },
    { "nan is an index of a typed array", nan_is_an_index_of_a_typed_array },
    { "a module is linked again", a_module_is_linked_again },
    { "a var does not hide a binding of the module", a_var_does_not_hide_a_binding_of_the_module },
    { "powers have the digits of Bun", powers_have_the_digits_of_bun },
    { "errors have the positions of Bun", errors_have_the_positions_of_bun },
    { "a token can be the target", a_token_can_be_the_target },
    { "a computed key is converted before its value", a_computed_key_is_converted_before_its_value },
    { "a default export is the completion value", a_default_export_is_the_completion_value },
    { "Promise has the members of Bun", promise_has_the_members_of_bun },
    { "prototypes have the member order of Bun", prototypes_have_the_member_order_of_bun },
    { "a look ahead leaves no error behind", a_look_ahead_leaves_no_error_behind },
    { "an instance has a field named prototype", an_instance_has_a_field_named_prototype },
    { "an import that is exported is found in a cycle", an_import_that_is_exported_is_found_in_a_cycle },
    { "syntax errors speak as in Bun", syntax_errors_speak_as_in_bun },
    { "a call takes many arguments", a_call_takes_many_arguments },
    { "a text that nests too deep is a range error", a_text_that_nests_too_deep_is_a_range_error },
    { "precompiled builtins can be read", precompiled_builtins_can_be_read },
    { "an error keeps its async context", an_error_keeps_its_async_context },
    { "a waiting function needs no resolving functions", a_waiting_function_needs_no_resolving_functions },
    { "a settled promise is not held by its functions", a_settled_promise_is_not_held_by_its_functions },
    { "an await asks for no block", an_await_asks_for_no_block },
    { "an awaited value dies after its step", an_awaited_value_dies_after_its_step },
    { "a function waits again and again", a_function_waits_again_and_again },
    { "a reaction is the job that it becomes", a_reaction_is_the_job_that_it_becomes },
    { "a handler that dies is told last", a_handler_that_dies_is_told_last },
    { "a promise is complete from the start", a_promise_is_complete_from_the_start },
    { "plain promises share the shape that is kept", plain_promises_share_the_shape_that_is_kept },
    { "whoever waits goes on in order", whoever_waits_goes_on_in_order },
    { "a plain promise is followed directly", a_plain_promise_is_followed_directly },
    { "a promise that cannot be followed rejects", a_promise_that_cannot_be_followed_rejects },
    { "a promise is counted as it lies", a_promise_is_counted_as_it_lies },
    { "changed promises are asked again", changed_promises_are_asked_again },
    { "promises settle in the order of Bun", promises_settle_in_the_order_of_bun },
    { "finally takes the short way of Bun", finally_takes_the_short_way_of_bun },
    { "finally without a species makes a plain promise", finally_without_a_species_makes_a_plain_promise },
    { "whoever writes to the promise loses the short way", whoever_writes_to_the_promise_loses_the_short_way },
    { "a generator awaits what return brings to its delegate", a_generator_awaits_what_return_brings_to_its_delegate },
    { "a delegate is not entered twice", a_delegate_is_not_entered_twice },
    { "a stopped return does not block a generator", a_stopped_return_does_not_block_a_generator },
    { "a stop closes no iterator", a_stop_closes_no_iterator },
    { "Promise.all asks for the species like Bun", promise_all_asks_for_the_species_like_bun },
    { "no promise takes a stop", no_promise_takes_a_stop },
    { "instanceof calls no function of the engine", instanceof_calls_no_function_of_the_engine },
    { "instanceof follows a long chain of bound functions", instanceof_follows_a_long_chain_of_bound_functions },
    { "a string gives its characters to a copy of properties", a_string_gives_its_characters_to_a_copy_of_properties },
    { "a copy skips a name that is gone", a_copy_skips_a_name_that_is_gone },
    { "keys, values and entries are those of the usual way", keys_values_and_entries_are_those_of_the_usual_way },
    { "only plain objects are listed in one walk", only_plain_objects_are_listed_in_one_walk },
    { "a wide number comes first", a_wide_number_comes_first },
    { "lists of names without memory", lists_of_names_without_memory },
    { "a copy takes a layout whole", a_copy_takes_a_layout_whole },
    { "a definition exchanges a value", a_definition_exchanges_a_value },
    { "a write below a namespace is refused", a_write_below_a_namespace_is_refused },
    { "private elements go on an object that takes nothing new", private_elements_go_on_an_object_that_takes_nothing_new },
    { "a sort writes back what it has read", a_sort_writes_back_what_it_has_read },
    { "a sort asks like Bun", a_sort_asks_like_bun },
    { "a typed sort compares the values that were there", a_typed_sort_compares_the_values_that_were_there },
    { "an accessor comes through a proxy", accessors_come_through_a_proxy },
    { "an iterator that fails is not closed", an_iterator_that_fails_is_not_closed },
    { "a new inside of a new keeps its arguments", a_new_inside_of_a_new_keeps_its_arguments },
    { "a constant is not there before its line", a_constant_is_not_there_before_its_line },
    { "a method can be named static", a_method_can_be_named_static },
    { "patterns and fields are parsed as in Bun", patterns_and_fields_are_parsed_as_in_bun },
    { "a regexp is text as in Bun", a_regexp_is_text_as_in_bun },
    { "many marks are put in order", many_marks_are_put_in_order },
    { "a name after a name is found", a_name_after_a_name_is_found },
    { "a list that gets shorter stays fast", a_list_that_gets_shorter_stays_fast },
    { "numbers are those of Bun", numbers_are_those_of_bun },
    { "a length that cannot be written is not read", a_length_that_cannot_be_written_is_not_read },
    { "a join inside itself gives an empty text", a_join_inside_itself_gives_an_empty_text },
    { "a date of one number is read as in Bun", a_date_of_one_number_is_read_as_in_bun },
    { "lastIndex is zero after a stop", last_index_is_zero_after_a_stop },
    { "withResolvers names its properties as Bun", with_resolvers_names_its_properties_as_bun },
    { "replace leaves out only what nobody sees", replace_leaves_out_only_what_nobody_sees },
    { "test and search need no list", test_and_search_need_no_list },
    { "test and search can be stopped", test_and_search_can_be_stopped },
    { "replace runs an expression once", replace_runs_an_expression_once },
    { "replace can be stopped between matches", replace_can_be_stopped_between_matches },
    { "replace fails as the usual way", replace_fails_as_the_usual_way },
    { "replace knows the realm of a function", replace_knows_the_realm_of_a_function },
    { "matching does not wait for replace", matching_does_not_wait_for_replace },
    { "match and split find what the usual way finds", match_and_split_find_what_the_usual_way_finds },
    { "one match is what the usual way finds", one_match_is_what_the_usual_way_finds },
    { "the list of a match is made at once", the_list_of_a_match_is_made_at_once },
    { "one match asks when somebody listens", one_match_asks_when_somebody_listens },
    { "a layout is looked at once", a_layout_is_looked_at_once },
    { "a first match is not replaced beyond the longest text", a_first_match_is_not_replaced_beyond_the_longest_text },
    { "split remembers the match at the end", split_remembers_the_match_at_the_end },
    { "match and split ask when somebody listens", match_and_split_ask_when_somebody_listens },
    { "match and split can be ended anywhere", match_and_split_can_be_ended_anywhere },
    { "flat texts are searched as all others", flat_texts_are_searched_as_all_others },
    { "one text is joined to itself", one_text_is_joined_to_itself },
    { "a few digits are a number", a_few_digits_are_a_number },
    { "a length below zero is none", a_length_below_zero_is_none },
    { "a cut array with holes keeps no element", a_cut_array_with_holes_keeps_no_element },
    { "a refused property leaves the length of an array", a_refused_property_leaves_the_length_of_an_array },
    { "a typed array passes on what a conversion throws", a_typed_array_passes_on_what_a_conversion_throws },
    { "drop keeps nothing", drop_keeps_nothing },
    { "a text beyond every BigInt is compared by its sign", a_text_beyond_every_bigint_is_compared_by_its_sign },
    { "a parameter is one variable", a_parameter_is_one_variable },
    { "a waiting function shares its parameters", a_waiting_function_shares_its_parameters },
    { "a parameter is not declared again", a_parameter_is_not_declared_again },
    { "eval keeps a var that is there", eval_keeps_a_var_that_is_there },
    { "a number is ordered beside a BigInt", a_number_is_ordered_beside_a_bigint },
    { "a next of another realm makes its pairs there", a_next_of_another_realm_makes_its_pairs_there },
    { "nothing does not ask its key", nothing_does_not_ask_its_key },
    { "then is asked as before", then_is_asked_as_before },
    { "a class can refuse to end extensions", a_class_can_refuse_to_end_extensions },
    { "an array iterator keeps its step when length runs it", an_array_iterator_keeps_its_step_when_length_runs_it },
    { "lists are made of own elements", lists_are_made_of_own_elements },
    { "a search finds the first place", a_search_finds_the_first_place },
    { "which expressions are shortened", which_expressions_are_shortened },
    { "expressions with many groups are shortened", expressions_with_many_groups_are_shortened },
    { "long searches can be stopped", long_searches_can_be_stopped },
    { "a search knows both cases of each letter", a_search_knows_both_cases_of_each_letter },
    { "a text is read with too little memory", a_text_is_read_with_too_little_memory },
    { "a refused write through a proxy is heard", a_refused_write_through_a_proxy_is_heard },
    { "layouts that share a place do not keep each other out", layouts_that_share_a_place_do_not_keep_each_other_out },
    { "what comes once is not kept", what_comes_once_is_not_kept },
    { "an eval is read with too little memory", an_eval_is_read_with_too_little_memory },
    { "a builtin that is not finished leaves nothing", a_builtin_that_is_not_finished_leaves_nothing },
    { "a list without room for its length is none", a_list_without_room_for_its_length_is_none },
    { "a handler only answers", a_handler_only_answers })
