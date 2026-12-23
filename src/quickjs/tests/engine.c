#include "harness.h"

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
        { "let {a}=undefined", "9" },
        { "for (const {a} of 5) {}", "16" },
        { "for (const [a] of [1]) {}", "12" },
        { "for (const {a} of [null]) {}", "16" },
        { "function* g() { yield* 5 } [...g()]", "24 32" },
        { "const { x: [a] } = {}", "12" },
        { "let { a = q } = {}", "11" },
        { "'use strict'; let o = { b: Object.freeze({ a: 1 }) }; delete o.b.a", "66" },
        { "let s = Symbol(); 'a' + s", "19" },
        { "let s = Symbol(); 'a' + s + 'b'", "25" },
        { "let s = Symbol(); s < 1", "19" },
        { "let o = { set x(v) { null.x } }; [o.x] = [1]", "26 34" },
        { "let o = { set x(v) { null.x } }; ({ a: o.x } = { a: 1 })", "26 42" },
        { "class A { constructor() { null.x } } new A", "31 38" },
        { "class A { constructor() { } } A()", "22 31" },
        { "let q = 1; q.x; class A { static { null.y } }", "40 17" },
        { "Math.max(1, ...5)", "16" },
        { "with (null) { }", "11" },
        { "let o = { p: { valueOf() { null.x } } }; o.p++", "32 43" },
        { "let x = 1; x && 1n + 1", "12" },
        { "let x = 0; Math.abs(1 + 1n + 1)", "21" },
        { "let x = 0; 2 + -x + 1n", "12" },
        { "let x = {}; x instanceof x.b + 1", "26" },
        { "let x = { valueOf() { null.x } }; x == 1", "27 35" },
        { "let x = { toString() { null.x } }; x + 'b' + 1", "28 36" },
        { "let o = {}; delete o.a[o]", "25" },
        { "'use strict'; const f = Object.freeze; delete f({ a: 1 }).a; ", "59" },
        { "let o = { [Symbol.iterator]() { return { next() { return 1 } } } }; for (let x of o) { Math.abs(1) }", "80" },
        { "let o = { [Symbol.iterator]() { return { next() { return {} }, return() { null.x } } } }; for (let x of o) { break }", "79 102" },
        { "let o = { [Symbol.iterator]() { return { next() { null.x } } } }; let [a] = o", "55 71" },
        { "let o = {}; let { a: { b } } = o", "32" },
        { "let o = {}; let { b } = o.a", "26" },
        { "let o = {}; let { b, ...c } = o.a", "32" },
        { "let o = {}; ({ ...o.a.b } = {})", "14" },
        { "const o = { m({ a: { b } }) { } }; o.m({})", "13 38" },
        { "for (const [k, { v }] of [[1]]) { }", "12" },
        { "for (const { k: [v] } of [{}]) { }", "17" },
        { "let x = {}; class E extends x.y { }", "29" },
        { "let x = {}; new Map(1, ...x.y)", "27" },
        { "function* g(o) { yield* o.a } g({}).next()", "25 37" },
        { "let o = {}; with (o.a) { }", "22" },
        { "let o = { toString() { null.x } }; ({ a: 1, [o]: 1 })", "28 46" },
        { "let o = { toString() { null.x } }; class A { [o]() { } }", "28 47" },
        { "const f = ({ a }) => { return a }; f()", "31 36" },
        { "const f = ({ a }) => a.b.c; f()", "22 29" },
        { "const f = function ({ a }) { return a }; f()", "37 42" },
        { "const f = (x, { a }) => { if (x) { return a } }; f()", "31 50" },
        { "let a, c = { d: 1 }; a.b = Math.abs(c.d)", "23" },
        { "const a = 1, c = { d: 1 }; a = c.d", "28" },
        { "'use strict'; const o = Object.freeze({ a: 1 }); o.a++", "52" },
        { "'use strict'; const o = Object.freeze({ a: 1 }); ++o.a", "52" },
        { "let o = { b: { set a(v) { null.x } } }, c = { d: 1 }; o.b.a = 1 + c.d", "31 58" },
        { "let o = {}, k = { toString() { null.x } }, c = { d: 1 }; o[k] = c.d", "36 59" },
        { "let c = { d: 1 }; class A { #p; t(o) { o.#p = c.d } } new A().t({})", "41 63" },
        { "let { a } = null; Math.abs(1)", "19" },
        { "class A { constructor() { Math.abs(1) } } A()", "22 43" },
        { "let o = { [Symbol.iterator]() { return { next() { return {} }, return() { null.x } } } }; (function () { for (let x of o) { return Math.abs(1) } })()", "79 117 148" },
        { "let o = { [Symbol.iterator]() { return { next() { return {} }, return() { null.x } } } }; a: for (; ;) for (let x of o) { Math.abs(1); continue a }", "79 115" },
        { "let o = {}, k = { toString() { null.x } }; for (o[k] of [1]) { }", "36 50" },
        { "let { a: { c } = {}, b: { d } } = { b: undefined }", "40" },
        { "let o = { set x(v) { null.x } }; ({ a: o.x, b: o.y } = { a: 1 })", "26 42" },
        { "'use strict'; ({\\n  a: 1n +\\n    1 })", "2:6" },
        { "new\\n  Map(5)", "2:3" },
        { "let n = 0, o = { [Symbol.iterator]() { return { next() { if (n++) null.x; return {} } } } }, p = { q: 0 }; (function () { for (const x of o) for (let i = 0; i < 1; i++, p.q++) { if (i) return } })()", "71 136 197" },
        { "'use strict'; const o = Object.freeze({ a: 0 }); o.a ||= 3", "54" },
        { "'use strict'; const o = Object.freeze({ a: 1 }), c = { d: 1 }; o.a &&= c.d", "68" },
        { "let { a } =\\n  null; function f({ a }) {\\n  return a } f()", "3:14" },
    };
    js("globalThis.columns = program => { try { (0, eval)(program) } catch (error) {"
       "  return error.stack.split('\\n').map(line => /<input>:([1-9]\\d*:\\d+)/.exec(line)?.[1].replace(/^1:/, '')).filter(Boolean).join(' ') } }; undefined");
    for (size_t i = 0; i < countof(places); i++) {
        char check[1024];
        snprintf(check, sizeof(check), "columns(\"%s\") === '%s'", places[i].program, places[i].columns);
        CHECK(holds(check));
    }
    js("delete globalThis.columns");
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
        { "try { inside(frame, () => { throw 1 }) } finally { null.x }", false },
        { "let kept; try { inside(frame, () => { throw 1 }) } catch (e) { kept = e } throw kept", false },
    };
    JSValue frame = JS_NewObject(ctx);
    JS_SetPropertyStr(ctx, ctx->global_obj, "frame", js_dup(frame));
    JS_SetPropertyStr(ctx, ctx->global_obj, "inside", JS_NewCFunction(ctx, run_inside, "inside", 2));
    js("globalThis.other = {}");
    for (size_t i = 0; i < countof(programs); i++) {
        JSValue result = JS_Eval(ctx, programs[i].text, strlen(programs[i].text), "thrown.js", JS_EVAL_TYPE_GLOBAL);
        CHECK(JS_IsException(result));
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
    js("delete globalThis.frame; delete globalThis.inside; delete globalThis.other");
}

static JSJobEntry *reaction_of(const char *promise)
{
    JSPromiseData *data = js_promise_of(lk_decode(js(promise)));
    return data ? js_promise_first(data) : NULL;
}

static void a_waiting_function_needs_no_resolving_functions(void)
{
    js("globalThis.waited = new Promise(go => { globalThis.go = go }); globalThis.result = (async () => await waited + 1)(); undefined");
    JSJobEntry *reaction = reaction_of("waited");
    CHECK(reaction && js_async_handler(reaction->argv[2]) && JS_IsUndefined(reaction->argv[0]));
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

static void a_reaction_is_the_job_that_it_becomes(void)
{
    const size_t *blocks = &rt->malloc_state.malloc_count;
    JSValue handler = lk_dup(js("(function () {})"));
    JSValueConst handlers[2] = { handler, handler }, nowhere[2] = { JS_UNDEFINED, JS_UNDEFINED };
    JS_FreeValue(ctx, js_promise_new_plain(ctx));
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

RUN_TESTS({ "prepare", prepare },
    { "rules of a class end with the class", rules_of_a_class_end_with_the_class },
    { "groups that take part together have different names", groups_that_take_part_together_have_different_names },
    { "local time is right around a change", local_time_is_right_around_a_change },
    { "nan is an index of a typed array", nan_is_an_index_of_a_typed_array },
    { "a module is linked again", a_module_is_linked_again },
    { "a var does not hide a binding of the module", a_var_does_not_hide_a_binding_of_the_module },
    { "powers have the digits of Bun", powers_have_the_digits_of_bun },
    { "errors have the positions of Bun", errors_have_the_positions_of_bun },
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
    { "a reaction is the job that it becomes", a_reaction_is_the_job_that_it_becomes },
    { "a handler that dies is told last", a_handler_that_dies_is_told_last },
    { "a promise is complete from the start", a_promise_is_complete_from_the_start },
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
    { "a sort writes back what it has read", a_sort_writes_back_what_it_has_read },
    { "a typed sort compares the values that were there", a_typed_sort_compares_the_values_that_were_there })
