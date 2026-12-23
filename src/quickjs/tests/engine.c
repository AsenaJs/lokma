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

RUN_TESTS({ "prepare", prepare },
    { "rules of a class end with the class", rules_of_a_class_end_with_the_class },
    { "groups that take part together have different names", groups_that_take_part_together_have_different_names },
    { "local time is right around a change", local_time_is_right_around_a_change },
    { "nan is an index of a typed array", nan_is_an_index_of_a_typed_array },
    { "a module is linked again", a_module_is_linked_again },
    { "a var does not hide a binding of the module", a_var_does_not_hide_a_binding_of_the_module },
    { "a look ahead leaves no error behind", a_look_ahead_leaves_no_error_behind },
    { "an instance has a field named prototype", an_instance_has_a_field_named_prototype },
    { "an import that is exported is found in a cycle", an_import_that_is_exported_is_found_in_a_cycle },
    { "syntax errors speak as in Bun", syntax_errors_speak_as_in_bun },
    { "a call takes many arguments", a_call_takes_many_arguments },
    { "precompiled builtins can be read", precompiled_builtins_can_be_read },
    { "an error keeps its async context", an_error_keeps_its_async_context })
