#include "harness.h"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static const struct { const char *source, *said; } cases[] = {
#include "cases.h"
};

static void errors_say_what_they_say_in_bun(void)
{
    js(
#include "run.h"
    );
    LkValue message_of = js("messageOf");
    for (size_t i = 0; i < countof(cases); i++) {
        size_t mark = lk_scope_open(runtime);
        LkValue source = lk_own(ctx, JS_NewString(ctx, cases[i].source));
        LkValue said = lk_call(ctx, message_of, LK_UNDEFINED, 1, &source);
        const char *text = JS_ToCString(ctx, lk_decode(said));
        bool is_same = text && !strcmp(text, cases[i].said);
        if (!is_same)
            printf("     %s\n       Bun:    %s\n       engine: %s\n", cases[i].source, cases[i].said, text ? text : "?");
        CHECK(is_same);
        JS_FreeCString(ctx, text);
        lk_scope_close(runtime, mark);
    }
    js("delete globalThis.messageOf");
}

static void thrown_errors_keep_their_kind_and_class_name(void)
{
    CHECK(JS_IsException(JS_ThrowInternalError(ctx, "stopped")));
    CHECK(JS_HasException(ctx));
    JSValue error = JS_GetException(ctx);
    CHECK(JS_IsUncatchableError(error));
    JS_FreeValue(ctx, error);

    JSClassID id = 0;
    JS_NewClassID(JS_GetRuntime(ctx), &id);
    CHECK(JS_NewClass(JS_GetRuntime(ctx), id, &(JSClassDef){ .class_name = "Widget" }) == 0);
    CHECK(!JS_GetOpaque2(ctx, JS_NULL, id));
    error = JS_GetException(ctx);
    CHECK(!JS_IsUncatchableError(error));
    const char *text = JS_ToCString(ctx, error);
    CHECK(text && !strcmp(text, "TypeError: Widget object expected"));
    JS_FreeCString(ctx, text);
    JS_FreeValue(ctx, error);
}

static void a_builtin_is_named_without_running_script(void)
{
    CHECK(holds("var ran = 0; Object.defineProperty(Array.prototype.map, 'name', { get() { ran++ }, configurable: true });"
                "try { [1].map() } catch (error) { ran === 0 && error.message === 'Array.prototype. callback must be a function' }"));
    CHECK(holds("Object.defineProperty(Array.prototype.map, 'name', { value: 'get renamed', configurable: true });"
                "try { [1].map() } catch (error) { error.message === 'Array.prototype.renamed callback must be a function' }"));
    CHECK(holds("Object.defineProperty(Array.prototype.map, 'name', { value: { toString() { ran++ } }, configurable: true });"
                "try { [1].map() } catch (error) { ran === 0 && error.message === 'Array.prototype. callback must be a function' }"));
    js("Object.defineProperty(Array.prototype.map, 'name', { value: 'map', configurable: true }); delete globalThis.ran");
}

static const struct { const char *source, *said; } stripped[] = {
    { "let o = {}; o.a(1, 2)", "o.a is not a function. (In 'o.a(...)', 'o.a' is undefined)" },
    { "let o = {}; o.a.b()", "undefined is not an object (evaluating 'o.a.b')" },
    { "let o = {}; o.a.b = 1", "undefined is not an object (evaluating 'o.a.b = ...')" },
    { "let o = {}; o['x y'].b", "undefined is not an object (evaluating 'o['x y'].b')" },
    { "let o = {}, k = 'a'; o[k][0]", "undefined is not an object (evaluating 'o[k][0]')" },
    { "let o = {}; o.a(...[1])", "o.a is not a function. (In 'o.a(...)', 'o.a' is undefined)" },
    { "let o = {}, chunk = 1; o.a(chunk)", "o.a is not a function. (In 'o.a(chunk)', 'o.a' is undefined)" },
    { "let o = {}, x = 1; o.a(x, null, true)", "o.a is not a function. (In 'o.a(x, null, true)', 'o.a' is undefined)" },
    { "let o = {}; new o.a(1)", "undefined is not a constructor (evaluating 'new o.a(...)')" },
    { "let o = {}; new o.a(...[1])", "undefined is not a constructor (evaluating 'new o.a(...)')" },
    { "let o = { f() {} }; o.f().g", "undefined is not an object (evaluating 'o.f().g')" },
    { "let o = {}; (o.a || o.b)()", "undefined is not a function" },
    { "let o = {}; (o.a || o.b).c", "undefined is not an object (evaluating '(...).c')" },
    { "let o = {}; this.a.b", "undefined is not an object (evaluating 'this.a.b')" },
    { "let o = {}; for (const x of o.a);", "undefined is not an object (evaluating 'o.a')" },
    { "let o = {}; const { a: { b } } = o", "Cannot destructure property 'b' from null or undefined value" },
    { "let o = {}; 'x' in o.a", "undefined is not an Object. (evaluating ''x' in o.a')" },
    { "let o = {}; o instanceof o", "Object is not a function. (evaluating 'o instanceof o')" },
    { "class A { #p; static t(x) { return x.#p } }; A.t({})", "Cannot access invalid private field (evaluating 'x.#p')" },
    { "let o = {}; Object.keys(o.a)", "undefined is not an object (evaluating 'Object.keys(...)')" },
};

/// What a program says that was written as bytecode, with its text or without, and read again.
static bool says_after_reading(const char *source, int flags, const char *said)
{
    char program[256];
    int length = snprintf(program, sizeof(program), "(function () { %s\n})", source);
    JSValue code = JS_Eval(ctx, program, length, "written.js", JS_EVAL_FLAG_COMPILE_ONLY);
    size_t size;
    uint8_t *bytes = JS_WriteObject(ctx, &size, code, JS_WRITE_OBJ_BYTECODE | flags);
    JS_FreeValue(ctx, code);
    JSValue function = JS_EvalFunction(ctx, JS_ReadObject(ctx, bytes, size, JS_READ_OBJ_BYTECODE));
    js_free(ctx, bytes);
    JSValue self = JS_NewObject(ctx);
    JSValue result = JS_Call(ctx, function, self, 0, NULL);
    JS_FreeValue(ctx, function);
    JS_FreeValue(ctx, self);
    bool has_thrown = JS_IsException(result);
    JS_FreeValue(ctx, result);
    JSValue error = JS_GetException(ctx);
    JSValue message = has_thrown ? JS_GetPropertyStr(ctx, error, "message") : JS_UNDEFINED;
    const char *text = JS_ToCString(ctx, message);
    bool is_same = has_thrown && text && !strcmp(text, said);
    if (!is_same)
        printf("     %s\n       expected: %s\n       engine:   %s\n", source, said, text ? text : "?");
    JS_FreeCString(ctx, text);
    JS_FreeValue(ctx, message);
    JS_FreeValue(ctx, error);
    return is_same;
}

static void a_program_without_text_names_what_it_can(void)
{
    for (size_t i = 0; i < countof(stripped); i++)
        CHECK(says_after_reading(stripped[i].source, JS_WRITE_OBJ_STRIP_SOURCE, stripped[i].said));
}

static void bytecode_with_its_text_quotes_it(void)
{
    CHECK(says_after_reading("let o = {}; o.a(1, 'b')", 0, "o.a is not a function. (In 'o.a(1, 'b')', 'o.a' is undefined)"));
    CHECK(says_after_reading("let o = {}; (() => { class A { static m() { o.a.b = 'c' } }; A.m() })()", 0,
        "undefined is not an object (evaluating 'o.a.b = 'c'')"));
    CHECK(holds("(function f(a) { return function g() { return a } }).toString() === 'function f(a) { return function g() { return a } }'"));
    CHECK(holds("(function f(a) { return function g() { return a } })().toString() === 'function g() { return a }'"));
}

static void a_message_goes_on_after_a_nul(void)
{
    CHECK(holds("try { eval(\"let o = {}; o.a('b\\0c')\") } catch (error) { error.message === \"o.a is not a function. (In 'o.a('b\\0c')', 'o.a' is undefined)\" }"));
    CHECK(holds("var text = 'a\\0b'; try { text() } catch (error) { error.message === \"text is not a function. (In 'text()', 'text' is \\\"a\\0b\\\")\" }"));
}

static void the_text_goes_with_the_last_function(void)
{
    js("var kept = eval('var before = 1; (function () { return missing.a })')");
    JS_RunGC(rt);
    CHECK(holds("kept.toString() === 'function () { return missing.a }'"));
    CHECK(holds("var missing; try { kept() } catch (error) { error.message === \"undefined is not an object (evaluating 'missing.a')\" }"));
    js("delete globalThis.kept");
}

static void a_private_setter_is_found_with_in(void)
{
    CHECK(holds("class A { set #x(v) {} static has(o) { return #x in o } }; A.has(new A) && !A.has({})"));
    CHECK(holds("class B { static set #x(v) {} static has(o) { return (() => #x in o)() } }; B.has(B) && !B.has(new B)"));
    CHECK(holds("class C { get #x() {} set #x(v) {} static has(o) { return #x in o } }; C.has(new C) && !C.has({})"));
    CHECK(holds("class D { set #x(v) {} static has(o) { return eval('#x in o') } }; D.has(new D) && !D.has({})"));
}

RUN_TESTS({ "errors say what they say in Bun", errors_say_what_they_say_in_bun },
    { "thrown errors keep their kind and class name", thrown_errors_keep_their_kind_and_class_name },
    { "a builtin is named without running script", a_builtin_is_named_without_running_script },
    { "a program without text names what it can", a_program_without_text_names_what_it_can },
    { "bytecode with its text quotes it", bytecode_with_its_text_quotes_it },
    { "a message goes on after a NUL", a_message_goes_on_after_a_nul },
    { "the text goes with the last function", the_text_goes_with_the_last_function },
    { "a private setter is found with in", a_private_setter_is_found_with_in })
