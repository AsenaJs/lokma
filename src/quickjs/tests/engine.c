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
    CHECK(!JS_HasException(ctx));
}

static void an_instance_has_a_field_named_prototype(void)
{
    CHECK(holds("new class { prototype = 1 }().prototype === 1 && new class { 'prototype' = 2 }().prototype === 2"));
    CHECK(holds("['static prototype', 'constructor', 'static constructor', `'constructor'`].every(field => { try { eval(`(class { ${field} })`); return false } catch (error) { return error instanceof SyntaxError } })"));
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
    { "an import that is exported is found in a cycle", an_import_that_is_exported_is_found_in_a_cycle })
