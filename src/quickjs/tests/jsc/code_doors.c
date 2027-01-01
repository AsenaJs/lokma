#include "../harness.h"

/// The doors of `engine/doors_code_today.h` and `doors_listing_today.h`: questions to code, each held against what the text of a program says. The numbers are counted by hand in the text.

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static JSCode *code(const char *source) { return js_function_code(lk_decode(js(source))); }
static bool is_name(JSAtom atom, const char *name)
{
    char buffer[ATOM_GET_STR_BUF_SIZE];
    return !strcmp(JS_AtomGetStr(ctx, buffer, sizeof(buffer), atom), name);
}
static bool is_text(const JSCode *asked, const char *text) { return js_code_text_length(asked) == strlen(text) && !memcmp(js_code_text(asked), text, strlen(text)); }

static void only_functions_of_a_script_have_code(void)
{
    CHECK(!code("Math.max") && !code("({})") && !code("1") && !code("(() => 1).bind(null)"));
    JSCode *arrow = code("globalThis.arrow = () => 1");
    CHECK(arrow && arrow == code("arrow") && js_object_code(JS_VALUE_GET_OBJ(lk_decode(js("arrow")))) == arrow);
    int ranges = -1;
    JSCode empty = { 0 };
    CHECK(!js_listing_ranges(&empty, &ranges) && ranges == 0);
    CHECK(!js_listing_captured(&empty, 0));
    CHECK(!js_value_code(lk_decode(js("arrow"))) && !js_value_code(JS_UNDEFINED));
    CHECK(js_value_code(js_code_value(arrow)) == arrow);
}

/// The flags stand in the order of JSCodeFlag: strict, built-in, prototype, derived, new.target, super(), super.x, arguments.
typedef struct Row { const char *source; bool flags[8]; int kind; } Row;
static void what_it_is(void)
{
    static const Row rows[] = {
        { "(function () {})", { 0, 0, 1, 0, 1, 0, 0, 1 }, JS_FUNC_NORMAL },
        { "(function () { 'use strict' })", { 1, 0, 1, 0, 1, 0, 0, 1 }, JS_FUNC_NORMAL },
        { "(() => 1)", { 0, 0, 0, 0, 0, 0, 0, 1 }, JS_FUNC_NORMAL },
        { "({ m() {} }).m", { 0, 0, 0, 0, 1, 0, 1, 1 }, JS_FUNC_NORMAL },
        { "(class { constructor() {} })", { 1, 0, 0, 0, 1, 0, 1, 1 }, JS_FUNC_NORMAL },
        { "(class extends Object { constructor() { super() } })", { 1, 0, 0, 1, 1, 1, 1, 1 }, JS_FUNC_NORMAL },
        { "(function* () {})", { 0, 0, 0, 0, 1, 0, 0, 1 }, JS_FUNC_GENERATOR },
        { "(async function () {})", { 0, 0, 0, 0, 1, 0, 0, 1 }, JS_FUNC_ASYNC },
        { "(async function* () {})", { 0, 0, 0, 0, 1, 0, 0, 1 }, JS_FUNC_ASYNC_GENERATOR },
    };
    for (size_t i = 0; i < countof(rows); i++) {
        const JSCode *asked = code(rows[i].source);
        for (JSCodeFlag flag = JSCodeFlag_strict; flag <= JSCodeFlag_mayUseArguments; flag++) {
            if (js_code_is(asked, flag) != rows[i].flags[flag])
                printf("     %s, flag %d is %d\n", rows[i].source, flag, js_code_is(asked, flag));
            CHECK(js_code_is(asked, flag) == rows[i].flags[flag]);
        }
        CHECK(js_code_kind(asked) == rows[i].kind);
    }
}

static void which_constructor(void)
{
    CHECK(js_code_is_class_constructor(code("(class { constructor(a = 1) { this.a = a } })")) && js_code_is_class_constructor(code("(class {})")));
    CHECK(js_code_is_class_constructor(code("(class extends Object {})")) && !js_code_is_class_constructor(code("(function () { return class {} })")));
    CHECK(!js_code_is_class_constructor(code("({ constructor() {} }).constructor")));
    CHECK(js_code_default_constructor(code("(class {})")) == JSDefaultConstructor_base);
    CHECK(js_code_default_constructor(code("(class extends Object {})")) == JSDefaultConstructor_derived);
    CHECK(js_code_default_constructor(code("(class { constructor() {} })")) == JSDefaultConstructor_none);
    CHECK(js_code_default_constructor(code("(function () {})")) == JSDefaultConstructor_none);
    CHECK(js_code_awaits(code("(async () => { await 1 })")) && !js_code_awaits(code("(async () => 1)")));
    CHECK(!js_code_awaits(code("(async () => async () => { await 1 })")) && !js_code_awaits(code("(() => 1)")));
}

static void where_it_comes_from(void)
{
    JSCode *asked = code("\n\n   (function named(a, b = 2, ...rest) { let x, y; return () => x + a })");
    CHECK(is_name(js_code_name(asked), "named") && is_name(js_code_file(asked), "test.js") && is_name(js_code_script(asked), "test.js"));
    CHECK(js_code_line(asked) == 3 && js_code_column(asked) == 5 && js_code_realm(asked) == ctx);
    CHECK(holds("var place = [Object.getOwnPropertyDescriptor(Function.prototype, 'lineNumber'), Object.getOwnPropertyDescriptor(Function.prototype, 'columnNumber')], f =\n     () => 1; place[0] && place[1] && (place[0].get.call(f) === 2 && place[1].get.call(f) === 6)"));
    CHECK(js_code_argument_count(asked) == 3 && js_code_captured_count(asked) == 0);
    CHECK(is_text(asked, "function named(a, b = 2, ...rest) { let x, y; return () => x + a }"));
    size_t length;
    const char *whole = js_code_whole_text(asked, &length);
    CHECK(whole && js_code_text(asked) == whole + 6 && length == 6 + strlen("function named(a, b = 2, ...rest) { let x, y; return () => x + a })"));
    CHECK(js_code_name(code("(() => 1)")) == JS_ATOM_NULL || js_code_name(code("(() => 1)")) == JS_ATOM_empty_string);
    int column;
    asked = code("(function () {\n  other()\n\n  ;last()\n})");
    CHECK(js_code_has_positions(asked) && js_code_position(ctx, asked, js_listing_length(asked) - 1, &column) == 4 && column == 4);
    CHECK(js_code_position(ctx, asked, 0, &column) == 2 && column == 3 && !js_code_has_positions(code("(class {})")));
    asked = code("(function (a, b = 2, ...rest) { let x, y; return () => x + a })");

    uint32_t cursor = 0;
    JSCode *inner = js_code_next_inner(asked, &cursor);
    CHECK(inner && js_code_captured_count(inner) == 2 && !js_code_next_inner(asked, &cursor));
    bool first = inner && is_name(js_code_captured_name(inner, 0), "x");
    CHECK(inner && is_name(js_code_captured_name(inner, first ? 0 : 1), "x") && is_name(js_code_captured_name(inner, first ? 1 : 0), "a"));
}

static JSValue compiled(const char *source) { return JS_Eval(ctx, source, strlen(source), "test.js", JS_EVAL_TYPE_GLOBAL | JS_EVAL_FLAG_COMPILE_ONLY); }

static void it_is_changed(void)
{
    JSValue program = compiled("(function a() { return function b() {} }); (function c() {}); 'last'");
    JSCode *asked = js_value_code(program);
    CHECK(asked && js_code_name(asked) == JS_ATOM__eval_);
    uint32_t cursor = 0;
    JSCode *a = js_code_next_inner(asked, &cursor), *c = js_code_next_inner(asked, &cursor);
    CHECK(a && c && is_name(js_code_name(a), "a") && is_name(js_code_name(c), "c") && !js_code_next_inner(asked, &cursor));
    JSAtom other = JS_NewAtom(ctx, "other.js"), maker = JS_NewAtom(ctx, "maker.js"), late = JS_NewAtom(ctx, "late.js");
    js_code_set_file(ctx, a, other);
    CHECK(js_code_file(a) == other && is_name(js_code_file(c), "test.js") && is_name(js_code_file(asked), "test.js"));
    js_code_set_script(ctx, a, maker);
    js_code_set_script(ctx, a, late);
    CHECK(js_code_script(a) == maker && js_code_script(asked) == maker);
    js_code_drop_text(rt, c);
    CHECK(!js_code_text(c) && !js_code_text_length(c) && js_code_script(c) == js_code_file(c) && js_code_text(a));
    js_code_mark_builtin(c);
    CHECK(js_code_is(c, JSCodeFlag_builtin) && !js_code_is(a, JSCodeFlag_builtin));
    JS_FreeAtom(ctx, other);
    JS_FreeAtom(ctx, maker);
    JS_FreeAtom(ctx, late);
    JS_FreeValue(ctx, program);

    program = compiled("(function () {})");
    CHECK(js_value_code(js_code_host_value(js_value_code(program))));
    js_code_set_host_value(ctx, js_value_code(program), JS_NewObject(ctx));
    CHECK(JS_IsObject(js_code_host_value(js_value_code(program))));
    JS_FreeValue(ctx, program);
    CHECK(JS_IsUndefined(js_code_host_value(code("(() => 1)"))));
}

/// The text of the file lies with the host. The text is a name as well, so the memory where a text of our own would have its length and its script is not zero.
static void the_text_lies_with_the_host(void)
{
    static const char source[] = "(function first() { return 1 })";
    JSValue program = compiled(source);
    size_t size;
    uint8_t *bytes = JS_WriteObject(ctx, &size, program, JS_WRITE_OBJ_BYTECODE | JS_WRITE_OBJ_STRIP_SOURCE | JS_WRITE_OBJ_SOURCE_PLACES);
    JS_FreeValue(ctx, program);
    JSAtom name = JS_NewAtom(ctx, source);
    JSValue text = JS_AtomToString(ctx, name);
    JSValue read = JS_ReadProgram(ctx, bytes, size, JS_READ_OBJ_BYTECODE, text);
    js_free(ctx, bytes);
    CHECK(JS_VALUE_GET_STRING(text)->hash != 0);
    uint32_t cursor = 0;
    JSCode *asked = js_value_code(read) ? js_code_next_inner(js_value_code(read), &cursor) : NULL;
    size_t length = 1;
    CHECK(asked && !js_code_text(asked) && !js_code_whole_text(asked, &length) && !length);
    CHECK(asked && js_code_script(asked) == js_code_file(asked));
    JSValue shown = asked ? js_code_text_value(ctx, asked) : JS_UNDEFINED;
    give("shown", lk_peek(shown));
    CHECK(holds("shown === 'function first() { return 1 }'"));
    JS_FreeValue(ctx, shown);
    JS_FreeValue(ctx, read);
    JS_FreeValue(ctx, text);
    JS_FreeAtom(ctx, name);
}

static JSAtom asked_name;
static JSValue ask(JSContext *of, JSValueConst this_value, int argc, JSValueConst *argv)
{
    JSWalk walk = js_walk_begin(rt);
    js_walk_next(&walk);
    int column = 0, line = walk.code && js_walk_has_position(&walk) ? js_code_position(of, walk.code, js_walk_position(&walk), &column) : 0;
    char text[96];
    snprintf(text, sizeof(text), "%s%s%s%s%s %d:%d", js_walk_is_in_try(&walk) ? "try " : "", js_walk_returns_result(&walk) ? "returns " : "",
        js_walk_is_at(&walk, JSStep_getVariable, asked_name) ? "get " : "", js_walk_is_at(&walk, JSStep_putVariable, asked_name) ? "put " : "",
        js_walk_is_at(&walk, JSStep_in, asked_name) ? "in " : "", line, column);
    return JS_NewString(of, text);
}

static void what_a_frame_does(void)
{
    JSValue global = JS_GetGlobalObject(ctx);
    JS_SetPropertyStr(ctx, global, "ask", JS_NewCFunction(ctx, ask, "ask", 0));
    JS_FreeValue(ctx, global);
    asked_name = JS_NewAtom(ctx, "looked");
    CHECK(holds("var said = ask() + ''; said === ' 1:12'"));
    CHECK(holds("said = (() => { try { return ask() + '' } catch { } })(); said === 'try  1:30'"));
    CHECK(holds("said = (() => { try { throw 1 } catch { return ask() + '' } })(); said.startsWith(' 1:')"));
    CHECK(holds("said = (() => { try { } catch { } return ask() + '' })(); said.startsWith(' 1:')"));
    CHECK(holds("said = (() => ask())(); said.startsWith('returns ')"));
    CHECK(holds("said = (() => ask(1, 2, 3, 4, 5))(); said.startsWith('returns ')"));
    CHECK(holds("said = (() => ask(...[1, 2]))(); said.startsWith('returns ')"));
    CHECK(holds("said = ((a) => a ? ask() : 1)(1); said.startsWith('returns ')"));
    CHECK(holds("said = (() => { let kept = ask(); return kept })(); said.startsWith(' 1:')"));
    JS_FreeAtom(ctx, asked_name);
}

static JSWalk seen;
static bool does_get, does_put, does_in, does_get_other;
static JSValue look(JSContext *of, JSValueConst this_value, int argc, JSValueConst *argv)
{
    JSAtom looked = JS_NewAtom(of, "looked"), other = JS_NewAtom(of, "other");
    seen = js_walk_begin(rt);
    js_walk_next(&seen);
    does_get = js_walk_is_at(&seen, JSStep_getVariable, looked);
    does_put = js_walk_is_at(&seen, JSStep_putVariable, looked);
    does_in = js_walk_is_at(&seen, JSStep_in, looked);
    does_get_other = js_walk_is_at(&seen, JSStep_getVariable, other);
    JS_FreeAtom(of, looked);
    JS_FreeAtom(of, other);
    return JS_TRUE;
}

static void what_a_frame_reads(void)
{
    JSValue global = JS_GetGlobalObject(ctx), function = JS_NewCFunction(ctx, look, "look", 0);
    JSAtom name = JS_NewAtom(ctx, "looked");
    JS_DefineProperty(ctx, global, name, JS_UNDEFINED, function, function, JS_PROP_HAS_GET | JS_PROP_HAS_SET | JS_PROP_HAS_CONFIGURABLE | JS_PROP_CONFIGURABLE);
    JS_SetPropertyStr(ctx, global, "look", function);
    JS_FreeAtom(ctx, name);
    JS_FreeValue(ctx, global);
    CHECK(holds("looked") && does_get && !does_put && !does_in && !does_get_other);
    js("looked = 1");
    CHECK(!does_get && does_put && !does_in && !does_get_other);
    CHECK(holds("globalThis.looked") && !does_get && !does_put && !does_in);
    CHECK(holds("'any' in new Proxy({}, { has: look })") && !does_get && !does_put && does_in);
}

static void its_memory(void)
{
    const JSCode *small = code("(() => 1)"), *large = code("((a, b) => { let c = 'one', d = ['two', 1.5]; return () => [a, b, c, d, 'three', 2.5] })");
    CHECK(js_code_size(small) >= sizeof(JSFunctionBytecode) + js_listing_length(small) && js_code_size(large) > js_code_size(small));
    CHECK(js_code_tables_size(large) >= js_code_text_length(large) + 4 * sizeof(JSVarDef));
    CHECK(js_code_own_constant_count(small) == 0 && js_code_own_constant_count(large) == js_listing_constant_count(large) && js_listing_constant_count(large) > 0);
}

RUN_TESTS({ "only functions of a script have code", only_functions_of_a_script_have_code }, { "what it is", what_it_is }, { "which constructor", which_constructor },
    { "where it comes from", where_it_comes_from }, { "it is changed", it_is_changed }, { "the text lies with the host", the_text_lies_with_the_host },
    { "what a frame does", what_a_frame_does }, { "what a frame reads", what_a_frame_reads }, { "its memory", its_memory })
