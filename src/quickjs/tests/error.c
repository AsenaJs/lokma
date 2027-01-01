#include "harness.h"
#include "../glue/error.c"

size_t Bun__stringSyntheticAllocationLimit = UINT32_MAX;
#include "../glue/language.c"

#include <pthread.h>
#include <signal.h>

JSContext *lk_realm_create_shadow(JSContext *from)
{
    return NULL;
}

LkValue LK_JS_CALL BunObject_getter_main(JSContext *context)
{
    return LK_UNDEFINED;
}

static LkValue reported;
static int reports;
static bool report_stops;
static LkValue exec_argv;
static bool is_trimmed;

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static LkValue stack_name_symbol;

LkValue lk_private_symbol(JSRuntime *runtime, LkPrivateName name)
{
    CHECK(runtime == rt && name == LK_PRIVATE_stackName);
    if (stack_name_symbol == LK_EMPTY)
        stack_name_symbol = js("globalThis.stackName ??= Symbol()");
    return stack_name_symbol;
}

static BunString text_of(const char *text)
{
    return (BunString){ .tag = LK_BUN_STRING_IMPL, .impl.wtf = lk_impl_create(text, strlen(text), false) };
}

static BunString wide_text_of(const uint16_t *text, size_t length)
{
    return (BunString){ .tag = LK_BUN_STRING_IMPL, .impl.wtf = lk_impl_create(text, length, true) };
}

static bool bun_equals(const BunString *string, const char *expected)
{
    if (string->tag == LK_BUN_STRING_EMPTY)
        return !*expected;
    if (string->tag != LK_BUN_STRING_IMPL)
        return false;
    LkStringImpl *impl = string->impl.wtf;
    LkStringView view = { impl->characters, impl->length, !(impl->hash_and_flags & LK_IMPL_8_BIT) };
    bool result = error_is_text(&view, 0, view.length, expected);
    if (!result)
        printf("     is: %.*s\n", (int)impl->length, (const char *)impl->characters);
    return result;
}

static bool takes(BunString string, const char *expected)
{
    bool result = bun_equals(&string, expected);
    error_drop_bun_string(&string);
    return result;
}

void Bun__remapStackFramePositions(void *bun_vm, ErrorZigFrame *frames, size_t count)
{
    CHECK(bun_vm == (void *)0x1234567890ull);
    for (size_t i = 0; i < count; i++) {
        if (frames[i].position.line < 0 || !frames[i].source_url.tag || frames[i].source_url.tag == LK_BUN_STRING_EMPTY)
            continue;
        LkStringImpl *impl = frames[i].source_url.impl.wtf;
        if (impl->length != 10 || memcmp(impl->characters, "/mapped.js", 10))
            continue;
        error_replace_bun_string(&frames[i].source_url, text_of("/src/original.ts"));
        frames[i].position.line += 100;
        frames[i].position.column += 1000;
        frames[i].remapped = true;
    }
}

void Bun__reportUnhandledError(JSContext *context, LkValue error)
{
    reports++;
    reported = error;
    give("reported", lk_exception_value(error));
    if (report_stops)
        JSC__JSGlobalObject__throwTerminationException(context);
}

void Bun__reportError(JSContext *context, LkValue error)
{
    Bun__reportUnhandledError(context, error);
}

BunString Bun__inspect_singleline(JSContext *context, LkValue value)
{
    JSValueConst arguments[] = { lk_decode(value) };
    JSValue json = JS_GetPropertyStr(context, context->global_obj, "inspect");
    if (JS_IsException(json))
        return (BunString){ .tag = LK_BUN_STRING_DEAD };
    JSValue text = JS_Call(context, json, JS_UNDEFINED, 1, arguments);
    JS_FreeValue(context, json);
    if (JS_IsException(text))
        return (BunString){ .tag = LK_BUN_STRING_DEAD };
    BunString result = lk_to_bun(context, text);
    JS_FreeValue(context, text);
    return result;
}

LkValue Bun__Process__getExecArgv(JSContext *context)
{
    return exec_argv;
}

static bool is_forbidden;

void lk_forbid_execution(JSRuntime *runtime)
{
    is_forbidden = true;
}

bool Bun__isCodeGenerationDisallowedByTrimming(void)
{
    return is_trimmed;
}

static LkValue run(const char *file, const char *source)
{
    return lk_own(ctx, JS_Eval(ctx, source, strlen(source), file, JS_EVAL_TYPE_GLOBAL));
}

static bool js_is(const char *expression, const char *expected)
{
    LkValue result = js(expression);
    if (result == LK_EMPTY) {
        JSValue error = JS_GetException(ctx);
        const char *text = JS_ToCString(ctx, error);
        printf("     threw: %s\n", text ? text : "?");
        JS_FreeCString(ctx, text);
        JS_FreeValue(ctx, error);
        return false;
    }
    const char *text = JS_ToCString(ctx, lk_decode(result));
    bool is_same = text && !strcmp(text, expected);
    if (!is_same)
        printf("     is: %s\n", text ? text : "?");
    JS_FreeCString(ctx, text);
    return is_same;
}

#define IS(expression, expected) CHECK(js_is(expression, expected))

static void give_function(const char *name, LkHostFunction *function)
{
    give(name, lk_own(ctx, lk_new_host_function(ctx, name, 0, function, false)));
}

static void installs(void)
{
    JS_SetMaxStackSize(rt, 6 << 20);
    lk_error_install(ctx);
    js("globalThis.names = e => Object.getOwnPropertyNames(e).join();"
       "globalThis.head = e => e.stack.split('\\n')[0];"
       "globalThis.inspect = v => JSON.stringify(v);"
       "globalThis.flags = (o, k) => { const d = Object.getOwnPropertyDescriptor(o, k);"
       " return ['writable', 'enumerable', 'configurable'].map(f => d[f] ? f[0] : '-').join('') }");
    give_function("makeError", jsFunctionMakeErrorWithCode);
    give_function("makeAbort", jsFunctionMakeAbortError);
    IS("flags(Error, 'stackTraceLimit')", "wec");
    IS("flags(Error, 'prepareStackTrace')", "w-c");
    IS("flags(Error, 'captureStackTrace')", "w-c");
    IS("[Error.stackTraceLimit, Error.captureStackTrace.length, Error.appendStackTrace.length, Error.prepareStackTrace.length, Error.prepareStackTrace.name].join()",
        "10,2,2,2,ErrorPrepareStackTrace");
    CHECK(holds("!('stack' in Error.prototype)"));
}

static void errors_have_the_properties_of_javascriptcore(void)
{
    IS("(() => { try {\nreturn { x: 1,\n    nowhere };\n } catch (e) { return [e.line, e.column].join() } })()", "3,5");
    IS("names(new Error('x'))", "message,originalLine,originalColumn,line,column,sourceURL,stack");
    IS("names(new Error('x', { cause: 1 }))", "message,cause,originalLine,originalColumn,line,column,sourceURL,stack");
    IS("names(new AggregateError([1], 'm', { cause: 3 }))", "message,cause,errors,originalLine,originalColumn,line,column,sourceURL,stack");
    IS("flags(new Error('x'), 'stack')", "w-c");
    IS("flags(new Error('x'), 'line')", "w-c");
    IS("(() => { const e = new Error('x'); return [e.line, typeof e.column, e.sourceURL].join() })()", "1,number,test.js");
    IS("(function outer() { return new Error('x') })().stack.replace(/:\\d+/g, '')", "Error: x\n    at outer (test.js)\n    at test.js");
    CHECK(holds("/^Error: x\\n    at outer \\(test\\.js:1:\\d+\\)\\n    at test\\.js:2:\\d+$/.test((function outer() { return new Error('x') })\n().stack)"));
    IS("(() => { const e = new Error('m'); e.stack = 5; return e.stack + flags(e, 'stack') })()", "5w-c");
    IS("(() => { const e = new Error('m'); e.stack = undefined; return String(e.stack) })()", "undefined");
    IS("(() => { const e = new Error('m'); delete e.stack; e.line; return names(e) })()", "message,originalLine,originalColumn,line,column,sourceURL");
    IS("(() => { const e = Object.freeze(new Error('m')); return head(e) })()", "Error: m");
}

static void the_position_stands_where_it_is_first_asked_for(void)
{
    IS("(() => { class Row extends Error { c0 = 1 } const e = new Row('m'); const first = names(e); e.stack; e.later = 2; return [first, names(e)].join(' ') })()",
        "message,c0,originalLine,originalColumn,line,column,sourceURL,stack message,c0,originalLine,originalColumn,line,column,sourceURL,stack,later");
    IS("(() => { const e = new Error('m'); e.added = 1; e.stack; return names(e) })()", "message,added,originalLine,originalColumn,line,column,sourceURL,stack");
    IS("(() => { const e = new Error('m'); e.line; e.added = 1; return names(e) })()", "message,originalLine,originalColumn,line,column,sourceURL,stack,added");
    IS("(() => { const e = new (class extends TypeError { c0 = 1 })('m'); return Reflect.ownKeys(e).join() })()",
        "message,c0,originalLine,originalColumn,line,column,sourceURL,stack");
    IS("(() => { class Row extends Error { c0 = 1 } const e = new Row('m'); return [Object.keys(e), e.originalLine === e.line, flags(e, 'originalLine')].join() })()", "c0,true,w-c");
    IS("(() => { const e = new Error('m'); e.added = 1; Object.preventExtensions(e); e.stack; return names(e) })()",
        "message,originalLine,originalColumn,line,column,sourceURL,stack,added");
}

static void a_position_of_the_program_stays_when_the_stack_is_made(void)
{
    IS("(() => { const e = new Error('m'); delete e.line; delete e.column; e.column = 'id'; e.line = '13'; e.stack; return [e.column, e.line].join() })()", "id,13");
    IS("(() => { const e = new Error('m'); delete e.line; delete e.column; e.column = 'id'; (function f() { Error.captureStackTrace(e) })(); e.stack; return e.column })()", "id");
    IS("(() => { const e = new Error('m'); delete e.line; delete e.sourceURL; (function f() { Error.captureStackTrace(e) })(); return [e.line, e.sourceURL, e.stack.includes('at f')].join() })()", ",,true");
}

static void a_stack_is_captured_again_as_in_the_stock_bun(void)
{
    IS("(() => { const made = []; for (const lock of [Object.freeze, Object.seal, Object.preventExtensions]) {"
       " for (const o of [new Error('m'), {}, { stack: 1 }, Object.defineProperty({}, 'stack', { value: 1, enumerable: true })]) {"
       " lock(o); (function f() { Error.captureStackTrace(o) })(); made.push(o.stack.includes('at f') && flags(o, 'stack') === 'w-c' && !Object.isExtensible(o)) } }"
       " return String(made.every(Boolean)) })()", "true");
}

static void a_capture_leaves_what_refuses_the_stack_as_it_was(void)
{
    const char *source = "import * as space from '/namespace.js'; globalThis.space = space; export let stack = 'export';";
    LkValue module = lk_own(ctx, JS_Eval(ctx, source, strlen(source), "/namespace.js", JS_EVAL_TYPE_MODULE));
    CHECK(module != LK_EMPTY);
    jobs();
    IS("(() => { Error.captureStackTrace(space); return [Reflect.deleteProperty(space, 'stack'), space.stack] })().join()", "false,export");
    js("space = undefined");
}

static void a_stack_is_captured_on_a_frozen_object_with_a_preparing_function(void)
{
    IS("(() => { Error.prepareStackTrace = () => 'P'; const made = [];"
       " for (const lock of [Object.freeze, Object.seal, Object.preventExtensions, o => o]) {"
       " for (const o of [new Error('m'), {}, Object.defineProperty({}, 'stack', { value: 1 })]) {"
       " lock(o); Error.captureStackTrace(o); made.push(o.stack) } } Error.prepareStackTrace = undefined; return made.join('') })()",
        "PPPPPPPPPPPP");
}

static void the_header_is_made_when_the_stack_is_read(void)
{
    IS("(() => { const e = new Error('m'); e.message = 'changed'; return head(e) })()", "Error: changed");
    IS("head(new (class A extends Error {})('m'))", "Error: m");
    IS("head(new (class A extends TypeError {})('m'))", "Error: m");
    IS("head(new (class A extends Error { constructor(m) { super(m); this.name = 'Foo' } })('m'))", "Foo: m");
    IS("head(new (class A extends Error { get name() { throw 1 } })('m'))", "Error: m");
    IS("head(new TypeError('m'))", "TypeError: m");
    IS("head(new Error())", "Error");
    IS("head(Object.assign(new Error('m'), { name: '' }))", "m");
    IS("new Error('').stack.slice(0, 13)", "Error\n    at ");
    IS("head(Object.assign(new Error('m'), { name: {} }))", "Error: m");
    IS("head(Object.assign(new Error('m'), { name: 5 }))", "5: m");
    IS("head(Object.assign(new Error('m'), { message: {} }))", "Error");
    IS("head(Object.defineProperty(new Error('m'), 'message', { get() { return 'G' } }))", "Error");
    IS("head(new Error('\\u0131\\ud800 \\u00e9'))", "Error: \u0131\xed\xa0\x80 \u00e9");
    CHECK(js("head(Object.assign(new Error('m'), { message: Symbol('q') }))") == LK_EMPTY);
    CHECK(threw("TypeError"));
}

static void the_limit_is_read_when_an_error_is_made(void)
{
    const char *const without[] = { "0", "'a'", "undefined", "-1", "NaN", "null" };
    for (size_t i = 0; i < countof(without); i++) {
        char source[200];
        snprintf(source, sizeof(source), "(() => { Error.stackTraceLimit = %s; const e = new Error('x'); Error.stackTraceLimit = 10; return names(e) + e.stack })()", without[i]);
        IS(source, "messageundefined");
    }
    IS("(() => { delete Error.stackTraceLimit; const e = new Error('x'); Error.stackTraceLimit = 10; return String(e.stack) })()", "undefined");
    js("globalThis.deep = (n, limit) => { Error.stackTraceLimit = limit; const r = m => m ? r(m - 1) + '' : new Error('x').stack; const s = r(n); Error.stackTraceLimit = 10; return s.split('\\n').length - 1 }");
    IS("deep(80, 1.9)", "1");
    IS("deep(80, 10)", "10");
    IS("deep(80, 70)", "70");
    IS("deep(80, Infinity)", "83");
    js("globalThis.inOrder = limit => { let f = () => new Error('x'); const names = ['f']; for (let i = 0; i < 40; i++) { const inner = f, name = 'f' + i; f = { [name]: () => { const e = inner(); return e } }[name]; names.push(name) }"
       " Error.stackTraceLimit = limit; const { stack } = f(); Error.stackTraceLimit = 10; const said = stack.split('\\n').slice(1).map(line => /at (\\S+)/.exec(line)[1]); return said.length === limit && said.join() === names.slice(0, limit).join() }");
    IS("[1, 15, 16, 17, 18, 30, 41].map(inOrder).join()", "true,true,true,true,true,true,true");
}

static void a_thrown_error_keeps_the_stack_it_was_made_with(void)
{
    IS("(() => { const e = new Error('kept'); try { (function thrower() { throw e })() } catch {} return e.stack.includes('thrower') })()", "false");
    IS("(() => { try { (function reader() { null.x })() } catch (e) { return e.stack.replace(/:\\d+/g, '').split('\\n').slice(1, 3).join() } })()", "    at reader (test.js),    at <anonymous> (test.js)");
    IS("(() => { try { [1].map(function each() { undefinedName }) } catch (e) { return e.stack.replace(/:\\d+/g, '').split('\\n').slice(1, 3).join() } })()", "    at each (test.js),    at map (native)");
    IS("(() => { try { new Array(-1) } catch (e) { return e.stack.replace(/:\\d+/g, '').split('\\n').slice(1, 3).join() } })()", "    at Array (native),    at <anonymous> (test.js)");
    IS("(() => { Error.stackTraceLimit = 0; const e = new Error('x'); Error.stackTraceLimit = 10; try { throw e } catch {} return String(e.stack) })()", "undefined");
}

static void columns_count_from_one_on_every_line(void)
{
    IS("eval('new Error(1)').stack.match(/<input>:(\\d+:\\d+)/)[1]", "1:10");
    IS("eval('\\nnew Error(1)').stack.match(/<input>:(\\d+:\\d+)/)[1]", "2:10");
    IS("eval('/*\u00e9*/new Error(1)').stack.match(/<input>:(\\d+:\\d+)/)[1]", "1:15");
    IS("eval('\\n/*\u00e9\u20ac*/new Error(1)').stack.match(/<input>:(\\d+:\\d+)/)[1]", "2:16");
    IS("eval('\\n/*\U0001f600*/new Error(1)').stack.match(/<input>:(\\d+:\\d+)/)[1]", "2:16");
    IS("eval('(`\u20ac\\n\u20ac`, \"\u0131\", ((a, b) => new Error(1))())').stack.match(/<input>:(\\d+:\\d+)/)[1]", "2:30");
    IS("(() => { try { new Function('/*\u00e9*/ a b') } catch (e) { return e.stack.match(/<parse> \\(<input>:(\\d+)/)[1] } })()", "3");
    IS("eval('  new Error(1)').stack.match(/<input>:(\\d+:\\d+)/)[1]", "1:12");
    IS("eval('\\n  new Error(1)').stack.match(/<input>:(\\d+:\\d+)/)[1]", "2:12");
}

static void a_call_is_where_its_callee_ends(void)
{
    static const struct {
        const char *source;
        const char *place;
    } calls[] = {
        { "fail(1)", "1:5" },
        { "fail(same(1))", "1:5" },
        { "same(fail(same(1)))", "1:10" },
        { "box.fail(same(1))", "1:9" },
        { "box . fail (same(1))", "1:11" },
        { "box['fail'](same(1))", "1:12" },
        { "box?.fail(same(1))", "1:10" },
        { "box.fail?.(same(1))", "1:11" },
        { "fail(...[same(1)])", "1:5" },
        { "fail`a${same(1)}`", "1:5" },
        { "new fail(same(1))", "1:9" },
        { "new box.fail(same(1))", "1:13" },
        { "new fail", "1:1" },
        { "(fail)(same(1))", "1:7" },
        { "fail(\n  same(1),\n  same(2)\n)", "1:5" },
        { "box\n  .fail(\n    same(1))", "2:8" },
        { "/*é😀*/box.über(same(1))", "1:16" },
        { "box.none.deeper", "1:9" },
        { "box.none.deeper(same(1))", "1:9" },
        { "same(1);box.none[same(1)]", "1:17" },
        { "1+box.none.deeper", "1:11" },
        { "same(box.none.deeper)+1", "1:14" },
        { "fail\n(1)", "1:5" },
        { "  fail\n  (same(1))", "1:7" },
        { "fail /* gap */ (1)", "1:5" },
        { "f\\u0061il(1)", "1:10" },
        { "  box.fail`a\n b`", "1:11" },
        { "  box.fail`a\n ${same(1)}`", "1:11" },
        { "  (fail)`a\n b`", "1:9" },
        { "x = 1, fail\n  `a`", "2:3" },
        { "new box\n .fail(same(1))", "2:7" },
    };
    js("globalThis.fail = (0, eval)('(function fail() { throw new Error(1) })\\n//# sourceURL=fail.js'); globalThis.same = x => x;"
       "globalThis.box = { fail, 'über': fail }; globalThis.x = 0;"
       "globalThis.place = source => { try { (0, eval)(source) } catch (e) { return e.stack.split('\\n').map(l => /<input>:(\\d+:\\d+)/.exec(l)?.[1]).filter(Boolean).at(-1) } }");
    for (size_t i = 0; i < sizeof(calls) / sizeof(calls[0]); i++) {
        give("source", lk_own(ctx, JS_NewString(ctx, calls[i].source)));
        IS("place(source)", calls[i].place);
    }
    IS("(() => { try { (0, eval)('class A { #m = fail; go() { this.#m(same(1)) } } new A().go()') } catch (e) { return /at go \\(<input>:(\\d+:\\d+)/.exec(e.stack)?.[1] } })()", "1:36");
}

static void the_files_of_an_executable_report_the_columns_of_compiled_text(void)
{
    static const char *const sources[] = { "new Error('x').stack", "((o) => o.m())({ m: () => new Error('x').stack })" };
    static const char *const places[][2] = { { "1:5", "1:10" }, { "1:31", "1:36" } };
    static const char *const files[] = { "/srv/app.js", "/$bunfs/root/app.js" };

    for (size_t source = 0; source < 2; source++) {
        for (size_t file = 0; file < 2; file++) {
            JSValue stack = JS_Eval(ctx, sources[source], strlen(sources[source]), files[file], JS_EVAL_TYPE_GLOBAL | lk_eval_flags_of_file(files[file], sources[source], strlen(sources[source])));
            give("compiled", lk_own(ctx, stack));
            IS("/app\\.js:(\\d+:\\d+)/.exec(compiled)[1]", places[source][file]);
        }
    }
}

static void every_line_terminator_counts_a_line(void)
{
    static const char *const forms[] = {
        "'/*' + s + '*/new Error()'", "'//x' + s + 'new Error()'", "'`' + s + '`;new Error()'",
        "\"'a\\\\\" + s + \"';new Error()\"", "'1;' + s + 'new Error()'",
    };
    js("globalThis.lines = make => ['\\n', '\\r', '\\r\\n', '\\u2028', '\\u2029'].map(s => /<input>:(\\d+)/.exec((0, eval)(make(s)).stack)[1]).join()");
    for (size_t i = 0; i < sizeof(forms) / sizeof(forms[0]); i++) {
        char source[200];
        snprintf(source, sizeof(source), "lines(s => %s)", forms[i]);
        IS(source, "2,2,2,2,2");
    }
    IS("lines(s => \"'a\" + (s.charCodeAt(0) > 99 ? s : '') + \"';\\nnew Error()\")", "2,2,2,3,3");
    IS("['\\n', '\\r', '\\r\\n', '\\u2028', '\\u2029'].map(s => /<input>:(\\d+:\\d+)/.exec((0, eval)('new Error/*' + s + '*/()').stack)[1]).join()", "1:10,1:10,1:10,1:10,1:10");
    IS("['\\n', '\\r', '\\r\\n', '\\u2028', '\\u2029'].map(s => /<input>:(\\d+:\\d+)/.exec((0, eval)('1;' + s + 'new Error/*' + s + '*/()').stack)[1]).join()", "2:10,2:10,2:10,2:10,2:10");
}

static void a_file_that_begins_with_the_pragma_of_a_bundle_reports_the_columns_of_compiled_text(void)
{
    static const char *const sources[] = { "// @bun\nnew Error('x').stack", "#!/usr/bin/env bun\n// @bun @bytecode\nnew Error('x').stack",
        "// a\n// @bun\nnew Error('x').stack" };
    static const char *const places[] = { "2:10", "3:10", "3:5" };

    for (size_t i = 0; i < 3; i++) {
        JSValue stack = JS_Eval(ctx, sources[i], strlen(sources[i]), "/srv/app.js", JS_EVAL_TYPE_GLOBAL | lk_eval_flags_of_file("/srv/app.js", sources[i], strlen(sources[i])));
        give("bundled", lk_own(ctx, stack));
        IS("/app\\.js:(\\d+:\\d+)/.exec(bundled)[1]", places[i]);
    }
}

static LkValue jsFunctionCompileFileOfExecutable(JSContext *context, LkCallFrame *call)
{
    static const char file[] = "/$bunfs/root/inner.js";
    static const char source[] = "(() => scriptName())()";
    return lk_own(context, JS_Eval(context, source, strlen(source), file, JS_EVAL_TYPE_GLOBAL | lk_eval_flags_of_file(file, source, strlen(source))));
}

static LkValue jsFunctionScriptName(JSContext *context, LkCallFrame *call)
{
    JSAtom name = JS_GetScriptOrModuleName(context, 1);
    JSValue text = JS_AtomToString(context, name);
    JS_FreeAtom(context, name);
    return lk_own(context, text);
}

static void a_file_compiled_under_a_script_is_not_text_of_that_script(void)
{
    give_function("compileFileOfExecutable", jsFunctionCompileFileOfExecutable);
    give_function("scriptName", jsFunctionScriptName);
    give("outer", run("/srv/outer.js", "compileFileOfExecutable()"));
    IS("outer", "/$bunfs/root/inner.js");
}

static void frames_are_named_as_in_node(void)
{
    js("globalThis.at = (s, i = 1) => s.split('\\n')[i].replace(/:\\d+/g, '').trim()");
    IS("at(new (class K { constructor() { this.s = new Error('x').stack } })().s)", "at new K (test.js)");
    IS("at(new (class { constructor() { this.s = new Error('x').stack } })().s)", "at <anonymous> (test.js)");
    IS("at(({ m() { return new Error('x').stack } }).m())", "at m (test.js)");
    IS("at(({ get q() { return new Error('x').stack } }).q)", "at get q (test.js)");
    IS("(() => { function zz() { return at(new Error('x').stack) } Object.defineProperty(zz, 'name', { value: 'over' }); return zz() })()", "at over (test.js)");
    IS("(() => { function zz() { return at(new Error('x').stack) } Object.defineProperty(zz, 'name', { get() { throw 1 } }); return zz() })()", "at zz (test.js)");
    IS("(() => { const f = (() => () => at(new Error('x').stack))(); f.displayName = 'shown'; return f() })()", "at shown (test.js)");
    IS("at(eval(\"new Error('x')\").stack)", "at <anonymous> (<input>)");
    IS("at((0, eval)(\"new Error('x')\").stack, 2)", "at eval (native)");
    IS("at(new Function(\"return new Error('x')\")().stack)", "at anonymous (<input>)");
    IS("(() => { try { new Function('a b') } catch (e) { return [at(e.stack), e.sourceURL].join() } })()", "at <parse> (<input>),test.js");
}

static void positions_are_those_of_the_original_file(void)
{
    run("/mapped.js", "\nglobalThis.mapped = function mapped() { return new Error('x') }\n");
    CHECK(holds("/^Error: x\\n    at mapped \\(\\/src\\/original\\.ts:102:10\\d\\d\\)\\n    at test\\.js:1:\\d+$/.test(mapped().stack)"));
    IS("(() => { const e = mapped(); return [names(e), e.line, e.originalLine, e.column - e.originalColumn, e.sourceURL, names(e), flags(e, 'originalLine')].join(' ') })()",
        "message,originalLine,originalColumn,line,column,sourceURL,stack 102 2 1000 /src/original.ts message,originalLine,originalColumn,line,column,sourceURL,stack w-c");
}

static void remaps_a_place_for_other_units(void)
{
    BunString url = text_of("/mapped.js");
    int32_t line = 3;
    int32_t column = 1;
    lk_error_remap_position(ctx, &url, &line, &column);
    CHECK(line == 103 && column == 1001);
    CHECK(takes(url, "/src/original.ts"));
    url = text_of("/plain.js");
    line = 3;
    column = 1;
    lk_error_remap_position(ctx, &url, &line, &column);
    CHECK(line == 3 && column == 1);
    CHECK(takes(url, "/plain.js"));
}

static void captures_a_stack_for_any_object(void)
{
    IS("(() => { const o = { name: 'N', message: 'M' }; const r = Error.captureStackTrace(o); return [r, head(o), flags(o, 'stack'), names(o)].join(' ') })()", " Error w-c name,message,stack");
    IS("(() => { const o = {}; (function a() { (function b() { Error.captureStackTrace(o, b) })() })(); return at(o.stack) })()", "at a (test.js)");
    IS("(() => { const o = new TypeError('T'); (function a() { (function b() { Error.captureStackTrace(o, b) })() })(); return [head(o), at(o.stack), names(o)].join(' ') })()",
        "TypeError: T at a (test.js) message,originalLine,originalColumn,line,column,sourceURL,stack");
    IS("(() => { const o = new TypeError('T'); o.stack; Error.captureStackTrace(o); return at(o.stack) })()", "at <anonymous> (test.js)");
    IS("(() => { const o = new TypeError('T'); Error.captureStackTrace(o, () => {}); return o.stack })()", "TypeError: T");
    IS("(() => { const o = {}; Error.captureStackTrace(o, () => {}); return o.stack })()", "Error");
    IS("(() => { const cuts = f => { const o = {}; Error.captureStackTrace(o, f); return o.stack }, P = Function.prototype, seen = new Set(); for (let i = 0; i < 400; i++)"
       " for (const f of [P.call, P.apply, Reflect.apply, Reflect.construct]) seen.add(cuts(f)).add(cuts.call(null, f)).add(cuts.apply(null, [f])).add(Reflect.apply(cuts, null, [f])); return [...seen].join() })()", "Error");
    IS("(() => { Error.stackTraceLimit = 0; const o = {}; Error.captureStackTrace(o); Error.stackTraceLimit = 10; return at(o.stack) })()", "at <anonymous> (test.js)");
    CHECK(js("Error.captureStackTrace(1)") == LK_EMPTY);
    CHECK(threw("TypeError") && holds("thrown.message === 'invalid_argument'"));
    CHECK(js("Error.captureStackTrace(new Proxy({}, {}))") == LK_EMPTY);
    CHECK(threw("TypeError"));
    JSClassID view = 0;
    JS_NewClassID(JS_GetRuntime(ctx), &view);
    JSClassDef definition = { .class_name = "ImportMetaEnv" };
    CHECK(JS_NewClass(JS_GetRuntime(ctx), view, &definition) == 0);
    runtime->module_env_class = view;
    give("view", lk_own(ctx, JS_NewObjectClass(ctx, view)));
    CHECK(js("Error.captureStackTrace(view)") == LK_EMPTY);
    CHECK(threw("TypeError") && holds("thrown.message === 'invalid_argument'"));
    runtime->module_env_class = 0;
    js("view = undefined");
}

static LkValue calls_its_argument(JSContext *context, LkCallFrame *frame)
{
    return lk_own(context, JS_Call(context, lk_decode(frame->argv[0]), JS_UNDEFINED, 0, NULL));
}

static void native_code_that_emits_leaves_no_frame(void)
{
    JSValue emit = lk_new_host_function(ctx, "emit", 1, calls_its_argument, false);
    JSValue listener = lk_decode(js("(function onMessage() { return new Error().stack.split('\\n').length + ' ' + new Error().stack.split('\\n')[1].trim().split(' ')[1] })"));
    JSValue listeners = js_dup(listener);
    JSValue result = JS_Call(ctx, emit, JS_UNDEFINED, 1, vc(&listeners));
    give("seen", lk_own(ctx, result));
    give("emit", lk_own(ctx, emit));
    JS_FreeValue(ctx, listeners);
    IS("seen", "2 onMessage");
    IS("(() => { const stack = emit(function listener() { return new Error().stack }); return stack.includes(' emit ') })()", "true");
}

static void a_tail_call_of_strict_code_leaves_no_frame(void)
{
    js("globalThis.named = f => { const o = {}; f(() => { Error.captureStackTrace(o); return 1 }); "
       "return o.stack.split('\\n').slice(1).map(l => l.trim().split(' ')[1]).filter(n => !n.includes(':') && n !== '<anonymous>').join() }");
    IS("named(leaf => { 'use strict'; function a() { return leaf() } function b(x) { return x ? a() : 0 } function keep() { const r = b(1); return r } keep() })",
        "keep");
    IS("named(leaf => { function a() { return leaf() } function keep() { const r = a(); return r } keep() })", "a,keep");
    IS("named(leaf => { 'use strict'; function a() { try { return leaf() } catch {} } function keep() { const r = a(); return r } keep() })", "a,keep");
    IS("named(leaf => { 'use strict'; function a() { for (const x of [0]) return leaf() } function keep() { const r = a(); return r } keep() })", "a,keep");
    IS("named(leaf => { 'use strict'; function a() { return leaf(...[]) } function keep() { const r = a(); return r } keep() })", "keep");
    IS("named(leaf => { 'use strict'; const o = { m() { return leaf() } }; function a() { return o.m(...[]) } function keep() { const r = a(); return r } keep() })", "keep");
    IS("named(leaf => { 'use strict'; const o = { get v() { return leaf() } }; function a() { return o.v } function keep() { const r = a(); return r } keep() })",
        "a,keep");
    IS("named(leaf => { 'use strict'; function A() { return leaf() } function keep() { new A(); return 1 } keep() })", "new,keep");
    IS("named(leaf => { 'use strict'; class C { constructor() { leaf() } } function a(l) { return new C(...l) } function keep() { const r = a([1]); return r } keep() })",
        "new,a,keep");
    js("delete globalThis.named");
}

static void tail_frames_can_be_kept(void)
{
    lk_error_keep_tail_frames();
    js("globalThis.named = f => { const o = {}; f(() => { Error.captureStackTrace(o); return 1 }); "
       "return o.stack.split('\\n').slice(1).map(l => l.trim().split(' ')[1]).filter(n => !n.includes(':') && n !== '<anonymous>').join() }");
    IS("named(leaf => { 'use strict'; function a() { return leaf() } function b(x) { return x ? a() : 0 } function keep() { const r = b(1); return r } keep() })",
        "a,b,keep");
    js("delete globalThis.named");
    error_keeps_tail_frames = false;
}

static void appends_the_frames_of_one_error_to_another(void)
{
    IS("(() => { const a = (function first() { return new Error('a') })(), b = (function second() { return new Error('b') })();"
       "Error.appendStackTrace(a, b); return [head(b), at(b.stack), at(b.stack, 4)].join() })()", "Error: b,at second (test.js),at first (test.js)");
    IS("(() => { const a = new Error('a'); const before = new Error('a').stack.split('\\n').length; Error.appendStackTrace(a, a); return a.stack.split('\\n').length === before })()", "true");
    CHECK(js("Error.appendStackTrace(1, 2)") == LK_EMPTY);
    CHECK(threw("TypeError"));
}

static void calls_prepare_stack_trace_when_the_stack_is_read(void)
{
    js("globalThis.prepared = (prepare, make = () => new Error('x')) => { const e = make(); Error.prepareStackTrace = prepare; try { return e.stack } finally { Error.prepareStackTrace = undefined } }");
    IS("(() => { let calls = 0; const r = prepared(() => ++calls); return r + ',' + calls })()", "1,1");
    IS("prepared((e, s) => [head(e), s.length, s[0].getFileName(), s[0].getLineNumber(), typeof s[0].getColumnNumber(), s[0].isNative(), s[0].isConstructor(), s[0].getFunctionName()].join(), function maker() { return new Error('x') })",
        "Error: x,3,test.js,1,number,false,false,maker");
    IS("prepared((e, s) => [s[1].isNative(), s[1].getFunctionName(), s[1].getLineNumber(), s[1].getFileName()].join(), () => [1].map(() => new Error('x'))[0])", "true,map,1,[unknown]");
    IS("prepared((e, s) => typeof s[0].getFunction() + typeof s[1].getFunction(), function sloppy() { return new Error('x') })", "functionfunction");
    IS("prepared((e, s) => typeof s[0].getFunction() + typeof s[1].getFunction(), function strict() { 'use strict'; return new Error('x') })", "undefinedundefined");
    IS("prepared((e, s) => typeof s[0].getFunction(), function makes() { let made; (function* body() { made = new Error('x') })().next(); return made })", "undefined");
    IS("prepared((e, s) => typeof s[0].getFunction(), function makes() { let made; (async function body() { made = new Error('x') })(); return made })", "undefined");
    IS("String(prepared(() => null))", "undefined");
    IS("prepared((e, s) => 'P' + head(new Error('in')))", "PError: in");
    IS("(() => { const e = new Error('x'); Error.prepareStackTrace = () => { throw new RangeError('in') }; try { e.stack } catch (t) { return t.name + head(e) } finally { Error.prepareStackTrace = undefined } })()", "RangeErrorError: x");
    IS("prepared(e => head(e), () => new (class A extends TypeError {})('m'))", "TypeError: m");
    IS("prepared(e => head(e), () => new (class A extends Error { get name() { throw new RangeError('bad') } })('z'))", "<error: RangeError: bad>");
    IS("prepared(e => head(e), () => new (class A extends Error { get name() { throw 1 } })('z'))", "<error>");
    IS("prepared((e, s) => s[0].getFileName() + ':' + s[0].getLineNumber(), mapped)", "/src/original.ts:102");
    js("globalThis.refused = function refused() { try { new   Map(5) } catch (e) { return e } }");
    IS("(() => { const shown = prepared((e, s) => s[1].getColumnNumber(), refused); return /refused \\(.*:(\\d+)\\)/.exec(refused().stack)[1] - shown })()", "6");
    IS("(() => { delete Error.prepareStackTrace; Error.prepareStackTrace = () => 'P'; const s = new Error('x').stack; Error.prepareStackTrace = undefined; return s })()", "P");
    IS("(() => { Error.prepareStackTrace = (e, s) => s.length; const o = {}; Error.captureStackTrace(o); Error.prepareStackTrace = undefined; return o.stack })()", "2");
}

static void gives_call_sites_every_method_of_v8(void)
{
    js("globalThis.sites = make => { Error.prepareStackTrace = (e, s) => s; try { return (make ?? (() => new Error('x')))().stack } finally { Error.prepareStackTrace = undefined } }");
    IS("Object.getOwnPropertyNames(Object.getPrototypeOf(sites()[0])).join()",
        "getThis,getTypeName,getFunction,getFunctionName,getMethodName,getFileName,getLineNumber,getColumnNumber,getScriptId,getEvalOrigin,"
        "getScriptNameOrSourceURL,isToplevel,isEval,isNative,isConstructor,isAsync,isPromiseAll,getPromiseIndex,toString,toJSON,constructor");
    IS("Object.keys(Object.getPrototypeOf(sites()[0])).join() + Object.getOwnPropertyNames(sites()[0]).length + Object.getOwnPropertySymbols(sites()[0]).length", "toJSON00");
    IS("Object.prototype.toString.call(sites()[0])", "[object CallSite]");
    CHECK(holds("var { constructor } = sites()[0]; constructor.name === 'CallSite' && constructor.length === 0 && constructor.prototype === Object.getPrototypeOf(sites()[0])"));
    CHECK(holds("[() => constructor(), () => new constructor()].every(run => { try { run() } catch (e) { return e.constructor === Error && e.message === 'Not supported' } })"));
    IS("(() => { const s = sites(function maker() { return new Error('x') })[0]; return [s.getThis(), s.getTypeName(), s.getMethodName(), s.getEvalOrigin(), s.getScriptNameOrSourceURL(), s.getScriptId() > 0, s.isToplevel(), s.isEval(), s.isAsync(), s.isPromiseAll(), s.getPromiseIndex()].join() })()",
        ",undefined,maker,,test.js,true,false,false,false,false,");
    IS("sites(function maker() { 'use strict'; return new Error('x') })[0].isToplevel()", "true");
    IS("(() => { const s = sites(() => eval('new Error(1)'))[0]; return [s.isEval(), s.isToplevel()].join() })()", "true,true");
    IS("(() => { const s = sites(() => [1].map(() => new Error('x'))[0])[1]; return [s.isNative(), s.getScriptId(), s.isToplevel(), String(s)].join() })()", "true,0,true,map (native)");
    IS("/^maker \\(test\\.js:\\d+:\\d+\\)$/.test(String(sites(function maker() { return new Error('x') })[0]))", "true");
    IS("/^new Made \\(test\\.js:\\d+:\\d+\\)$/.test(String(sites(() => { function Made() { this.e = new Error('x') } return new Made().e })[0]))", "true");
    IS("(() => { const s = sites(function maker() { return new Error('x') })[0]; const j = s.toJSON(); return [Object.keys(j).join(' '), j.sourceURL, j.lineNumber === s.getLineNumber(), j.columnNumber === s.getColumnNumber(), j.functionName].join() })()",
        "sourceURL lineNumber columnNumber functionName,test.js,true,true,maker");
    IS("['call', 'apply', 'reflect'].map(how => { const made = () => new Error('x'); const via = function through() { return how === 'call' ? made.call(null) : how === 'apply' ? made.apply(null) : Reflect.apply(made, null, []) };"
       " return sites(via).map(s => s.isNative() && ['call', 'apply'].includes(s.getFunctionName())).includes(true) }).join()", "false,false,false");
    IS("sites(function through() { return Reflect.construct(function Made() { this.e = new Error('x') }, []).e }).slice(0, 2).map(s => s.getFunctionName()).join()", "Made,through");
    IS("(() => { const p = Object.getPrototypeOf(sites()[0]); try { p.isEval.call({}) } catch (e) { return e.name + p.getEvalOrigin.call(1) } })()", "TypeErrorundefined");
}

static void the_default_prepare_stack_trace_formats(void)
{
    LkValue prepare = lk_own(ctx, js_dup(WriteBarrier_get(&error_realm(ctx)->default_prepare)));
    give("prepare", prepare);
    IS("prepare({ name: 'N', message: 'M' })", "N: M");
    IS("prepare({ name: 'N', message: 'M' }, ['a', {}, null])", "N: M\n    at a\n    at [object Object]\n    at null");
    IS("prepare(new Error('x'), [])", "Error: x");
    IS("prepared((e, s) => prepare(e, s).replace(/:\\d+/g, ''), function maker() { return [1].map(() => new Error('x'))[0] }).split('\\n').slice(0, 4).join()",
        "Error: x,    at <anonymous> (test.js),    at map (native),    at maker (test.js)");
    CHECK(js("prepare(1)") == LK_EMPTY);
    CHECK(threw("TypeError"));
    CHECK(js("prepare({ name: Symbol() }, [])") == LK_EMPTY);
    CHECK(threw("TypeError"));
    CHECK(js("prepare({}, [{ toString() { throw new RangeError('item') } }])") == LK_EMPTY);
    CHECK(threw("RangeError"));
}

static void a_stack_shows_who_awaits(void)
{
    js("globalThis.result = undefined;"
       "async function a1() { await null; await null; throw new Error('as') }"
       "async function a2() { await a1() }"
       "async function a3() { await Promise.all([a2()]) }"
       "async function a4() { return a3() }"
       "async function a5() { await a4().then(x => x) }"
       "a5().catch(e => { result = e.stack.replace(/:\\d+/g, '') })");
    jobs();
    IS("result", "Error: as\n    at a1 (test.js)\n    at async a2 (test.js)\n    at async a3 (test.js)\n    at async a5 (test.js)");

    lk_private_symbol(rt, LK_PRIVATE_stackName);
    js("const named = { async 'a.one'() { await null; await null; throw new Error('n') } }['a.one'];"
       "const tagged = { async m() { await named() } }.m; tagged[stackName] = 'from.stackName';"
       "const method = { async m2() { await tagged() } }.m2; method.displayName = 'displayed';"
       "async function source() { await method() } Object.defineProperty(source, 'name', { value: 'renamed' });"
       "const shown = () => { throw new Error('s') }; shown.displayName = 'displayed';"
       "source().catch(e => { result = e.stack.replace(/:\\d+/g, '') + ' ' });"
       "try { shown() } catch (e) { result2 = e.stack.split('\\n')[1].trim().replace(/:\\d+/g, '') }");
    jobs();
    IS("result", "Error: n\n    at a.one (test.js)\n    at async from.stackName (test.js)\n    at async m2 (test.js)\n    at async source (test.js) ");
    IS("result2", "at displayed (test.js)");
}

static void a_stack_shows_who_awaits_keyed_promises(void)
{
    CHECK(lk_language_define_keyed_promises(ctx));
    js("globalThis.result = undefined;"
       "async function k1() { await null; await null; throw new Error('as') }"
       "async function k2() { await Promise.allKeyed({ a: k1() }) }"
       "async function k3() { try { await k2() } catch (e) { return e.stack } }"
       "async function k4() { return (await Promise.allSettledKeyed({ a: k3() })).a.value }"
       "async function k5() { await null; await null; return new Error('settled').stack }"
       "async function k6() { return (await Promise.allSettledKeyed({ a: k5() })).a.value }"
       "Promise.all([k4(), k6()]).then(stacks => { result = stacks.join().replace(/:\\d+/g, '') })");
    jobs();
    IS("result", "Error: as\n    at k1 (test.js)\n    at async k2 (test.js)\n    at async k3 (test.js)\n    at async k4 (test.js),Error: settled\n    at k5 (test.js)\n    at async k6 (test.js)");
}

static LkValue make_pending_promise(void)
{
    return js("(() => { const p = new Promise(r => { globalThis.settle = r }); (async function waiter() { await p })(); return p })()");
}

static void native_errors_get_the_stack_of_what_awaits(void)
{
    LkValue promise = make_pending_promise();
    jobs();
    BunString message = text_of("native");
    LkValue error = BunString__toErrorInstance(&message, ctx, 1);
    error_drop_bun_string(&message);
    give("e", error);
    IS("[e.name, e.message, names(e), String(e.stack)].join()", "TypeError,native,message,undefined");
    Bun__attachAsyncStackFromPromise(ctx, error, promise);
    IS("e.stack.replace(/:\\d+/g, '')", "TypeError: native\n    at async waiter (test.js)");
    CHECK(!Bun__preferAsyncStackFromPromise(ctx, error, promise));
    LkValue own = js("globalThis.e = (function maker() { return new Error('own') })()");
    Bun__attachAsyncStackFromPromise(ctx, own, promise);
    CHECK(Bun__preferAsyncStackFromPromise(ctx, own, js("Promise.resolve(1)")) == false);
    CHECK(Bun__preferAsyncStackFromPromise(ctx, own, promise));
    IS("e.stack.replace(/:\\d+/g, '')", "Error: own\n    at async waiter (test.js)");
    LkValue kept = js("globalThis.e = (function maker() { return new Error('own') })()");
    Bun__attachAsyncStackFromPromise(ctx, kept, promise);
    Bun__attachAsyncStackFromPromise(ctx, kept, LK_EMPTY);
    Bun__attachAsyncStackFromPromise(ctx, js("({})"), promise);
    IS("at(e.stack)", "at maker (test.js)");
    js("settle()");
    jobs();
}

static JSContext *scope_storage;

static void scopes_see_what_is_pending(void)
{
    TopExceptionScope__construct(&scope_storage, ctx, "function", "file", 1, 8, 8);
    CHECK(TopExceptionScope__pureException(&scope_storage) == LK_EMPTY);
    TopExceptionScope__assertNoException(&scope_storage);
    CHECK(Bun__Bindgen__exceptionPresenceMatches(ctx, false) && !Bun__Bindgen__exceptionPresenceMatches(ctx, true));
    CHECK(js("throw 1") == LK_EMPTY);
    CHECK(JSGlobalObject__hasException(ctx));
    CHECK(Bun__Bindgen__exceptionPresenceMatches(ctx, true) && !Bun__Bindgen__exceptionPresenceMatches(ctx, false));
    LkValue cell = TopExceptionScope__exceptionIncludingTraps(&scope_storage);
    CHECK(cell != LK_EMPTY && JSC__JSValue__isException(cell, rt));
    CHECK(lk_exception_value(cell) == js("1") && lk_exception_value(js("2")) == js("2"));
    CHECK(JSC__JSValue__toError_(cell) == js("1"));
    CHECK(JSC__JSValue__isAnyError(cell) && !JSC__JSValue__isTerminationException(cell));
    CHECK(JSC__Exception__asJSValue(cell) == cell);
    CHECK(!TopExceptionScope__takeTerminationOutsideScript(&scope_storage));
    TopExceptionScope__clearExceptionExceptTermination(&scope_storage);
    CHECK(!JSGlobalObject__hasException(ctx));
    TopExceptionScope__destruct(&scope_storage);
    CHECK(JSGlobalObject__tryTakeException(ctx) == LK_EMPTY);
    js("throw new RangeError('taken')");
    LkValue taken = JSGlobalObject__tryTakeException(ctx);
    CHECK(!JSGlobalObject__hasException(ctx) && JSC__JSValue__isException(taken, rt));
    give("taken", JSC__JSValue__toError_(taken));
    IS("taken.name", "RangeError");
    JSC__VM__throwError(rt, ctx, taken);
    CHECK(threw("RangeError") && holds("thrown === taken"));
    Bun__Bindgen__throwToCaller(ctx, js("new TypeError('to')"));
    CHECK(threw("TypeError"));
    js("throw 1");
    JSGlobalObject__clearException(ctx);
    CHECK(!JSGlobalObject__hasException(ctx));
    js("throw 1");
    CHECK(JSGlobalObject__clearExceptionExceptTermination(ctx) && !JSGlobalObject__hasException(ctx));
    js("throw 1");
    Bun__GlobalObject__clearExceptionsForExit(ctx);
    CHECK(!JSGlobalObject__hasException(ctx));
    CHECK(JSC__JSValue__toError_(js("({ message: 'no' })")) == LK_EMPTY && JSC__JSValue__toError_(js("5")) == LK_EMPTY);
    static const char *const no_errors[] = { "Object.create(Error.prototype)", "new Proxy(new Error, {})", "[]", "(() => {})", "Promise.resolve()", "null", "undefined", "'Error'", "1n", "1.5", "Symbol('Error')", "false" };
    for (size_t i = 0; i < countof(no_errors); i++)
        CHECK(JSC__JSValue__toError_(js(no_errors[i])) == LK_EMPTY);
    static const char *const errors[] = { "new (class Mine extends TypeError {})", "new AggregateError([])", "Object.setPrototypeOf(new Error, null)" };
    for (size_t i = 0; i < countof(errors); i++) {
        LkValue one = js(errors[i]);
        CHECK(one != LK_EMPTY && JSC__JSValue__toError_(one) == one);
    }
    LkValue error = js("globalThis.kept = new Error('y')");
    CHECK(JSC__JSValue__toError_(error) == error && JSC__JSValue__isAnyError(error) && !JSC__JSValue__isAnyError(js("({})")) && !JSC__JSValue__isAnyError(LK_TRUE));
    js("kept = undefined");
}

static bool forbidden(void)
{
    bool result = is_forbidden;
    is_forbidden = false;
    return result;
}

static LkValue stops_from_script(JSContext *context, LkCallFrame *frame)
{
    CHECK(JSC__VM__terminationException(rt) != LK_EMPTY);
    JSC__JSGlobalObject__throwTerminationException(context);
    JSC__JSGlobalObject__throwTerminationException(context);
    CHECK(JSC__JSGlobalObject__hasPendingTerminationException(context));
    CHECK(!Bun__VM__takeTerminationOutsideScript(context));
    return LK_EMPTY;
}

static void says_whether_a_call_has_thrown(void)
{
    CHECK(!Bun__RETURN_IF_EXCEPTION(ctx));
    js("throw new RangeError('no')");
    CHECK(Bun__RETURN_IF_EXCEPTION(ctx) && Bun__RETURN_IF_EXCEPTION(ctx));
    CHECK(JS_IsException(JS_Throw(ctx, JS_EXCEPTION)));
    CHECK(threw("RangeError"));
    CHECK(!Bun__RETURN_IF_EXCEPTION(ctx));
    JSC__VM__notifyNeedTermination(rt);
    CHECK(!JSGlobalObject__hasException(ctx) && Bun__RETURN_IF_EXCEPTION(ctx));
    CHECK(JSC__JSGlobalObject__hasPendingTerminationException(ctx));
    JSGlobalObject__clearTerminationException(ctx);
    CHECK(!Bun__RETURN_IF_EXCEPTION(ctx));
}

static void a_termination_cannot_be_caught(void)
{
    give_function("stop", stops_from_script);
    js("globalThis.seen = ''");
    CHECK(js("try { [1].forEach(() => stop()) } catch { seen += 'catch' } finally { seen += 'finally' }") == LK_EMPTY);
    IS("seen", "");
    CHECK(JSC__JSGlobalObject__hasPendingTerminationException(ctx) && JSGlobalObject__hasException(ctx));
    CHECK(!JSGlobalObject__clearExceptionExceptTermination(ctx));
    JSGlobalObject__clearException(ctx);
    LkValue cell = JSGlobalObject__tryTakeException(ctx);
    CHECK(JSC__JSValue__isTerminationException(cell) && JSC__JSValue__isException(cell, rt) && cell == JSC__VM__terminationException(rt));
    CHECK(JSC__JSValue__toError_(cell) == LK_EMPTY);
    CHECK(JSC__JSGlobalObject__hasPendingTerminationException(ctx));
    CHECK(Bun__Bindgen__exceptionPresenceMatches(ctx, false));
    CHECK(Bun__VM__takeTerminationOutsideScript(ctx) && forbidden() && !JSGlobalObject__hasException(ctx));
    CHECK(!Bun__VM__takeTerminationOutsideScript(ctx) && !forbidden());
    js("stop()");
    JSGlobalObject__clearTerminationException(ctx);
    CHECK(!JSGlobalObject__hasException(ctx) && !error_runtime(rt)->has_termination_request);
    js("throw 1");
    JSGlobalObject__clearTerminationException(ctx);
    CHECK(JSGlobalObject__hasException(ctx));
    JSGlobalObject__clearException(ctx);
}

static LkValue ask_to_stop(JSContext *context, LkCallFrame *frame)
{
    JSC__VM__notifyNeedTermination(rt);
    return LK_UNDEFINED;
}

static LkValue drop_error(JSContext *context, LkCallFrame *frame)
{
    JSValue result = JS_Call(context, lk_decode(frame->argv[0]), JS_UNDEFINED, 0, NULL);
    if (JS_IsException(result))
        JS_FreeValue(context, JS_GetException(context));
    JS_FreeValue(context, result);
    return LK_UNDEFINED;
}

/// The request to stop stands until the host has taken the termination. Here somebody drops the first one, as many places of the glue may: the next step
/// of the script is stopped again.
static void a_termination_comes_again_until_it_is_seen(void)
{
    give_function("askToStop", ask_to_stop);
    give_function("dropError", drop_error);
    js("globalThis.steps = 0; dropError(() => { askToStop(); for (;;); }); for (let i = 0; i < 30000; i++) steps++");
    CHECK(JSC__JSGlobalObject__hasPendingTerminationException(ctx));
    JSGlobalObject__clearTerminationException(ctx);
    IS("steps", "0");
    IS("(() => { let n = 0; for (let i = 0; i < 30000; i++) n++; return n })()", "30000");
    js("delete globalThis.steps; delete globalThis.askToStop; delete globalThis.dropError");
}

static void *notify(void *opaque)
{
    JSC__VM__notifyNeedTermination(opaque);
    return NULL;
}

static void another_thread_stops_a_loop(void)
{
    pthread_t thread;
    CHECK(pthread_create(&thread, NULL, notify, rt) == 0);
    CHECK(js("for (;;) try { for (;;) ; } catch {}") == LK_EMPTY);
    pthread_join(thread, NULL);
    CHECK(JSC__JSGlobalObject__hasPendingTerminationException(ctx));
    CHECK(Bun__VM__takeTerminationOutsideScript(ctx) && forbidden());
    notify(rt);
    TopExceptionScope__construct(&scope_storage, ctx, "function", "file", 1, 8, 8);
    CHECK(TopExceptionScope__pureException(&scope_storage) == LK_EMPTY);
    CHECK(JSC__JSValue__isTerminationException(TopExceptionScope__exceptionIncludingTraps(&scope_storage)));
    CHECK(TopExceptionScope__takeTerminationOutsideScript(&scope_storage) && forbidden());
    CHECK(TopExceptionScope__exceptionIncludingTraps(&scope_storage) == LK_EMPTY);
    TopExceptionScope__destruct(&scope_storage);
}

static void *notify_the_blocked(void *opaque)
{
    JSRuntime *blocked = opaque;
    for (bool is_blocked = false; !is_blocked;) {
        js_mutex_lock(&js_atomics_mutex);
        is_blocked = blocked->atomics_waiter != NULL;
        js_mutex_unlock(&js_atomics_mutex);
    }
    JSC__VM__notifyNeedTermination(blocked);
    return NULL;
}

static void another_thread_ends_a_wait(void)
{
    pthread_t thread;
    JS_SetCanBlock(rt, true);
    js("globalThis.seen = ''; globalThis.cells = new Int32Array(new SharedArrayBuffer(4))");
    CHECK(pthread_create(&thread, NULL, notify_the_blocked, rt) == 0);
    CHECK(js("try { Atomics.wait(cells, 0, 0); seen += 'on' } catch { seen += 'catch' } finally { seen += 'finally' }") == LK_EMPTY);
    pthread_join(thread, NULL);
    CHECK(JSC__JSGlobalObject__hasPendingTerminationException(ctx));
    CHECK(Bun__VM__takeTerminationOutsideScript(ctx) && forbidden());
    IS("seen", "");
    notify(rt);
    CHECK(js("Atomics.wait(cells, 0, 0, 60000); seen += 'on'") == LK_EMPTY);
    CHECK(Bun__VM__takeTerminationOutsideScript(ctx) && forbidden());
    IS("seen", "");
}

static LkValue asks_for_the_end(JSContext *context, LkCallFrame *frame)
{
    JSC__VM__notifyNeedTermination(JS_GetRuntime(context));
    if (!frame->argc)
        return LK_TRUE;
    JS_Throw(context, lk_dup(frame->argv[0]));
    return LK_EMPTY;
}

static void a_script_ends_where_it_asks_to(void)
{
    give_function("end", asks_for_the_end);
    js("globalThis.seen = ''");
    CHECK(js("try { end(); seen += 'on' } catch { seen += 'catch' } finally { seen += 'finally' }") == LK_EMPTY);
    CHECK(JSC__JSGlobalObject__hasPendingTerminationException(ctx));
    CHECK(Bun__VM__takeTerminationOutsideScript(ctx) && forbidden());
    CHECK(js("try { end(1) } catch { seen += 'catch' }; seen += 'on'") == LK_EMPTY);
    CHECK(Bun__VM__takeTerminationOutsideScript(ctx) && forbidden());
    IS("seen", "");
    CHECK(js("seen + 'again'") != LK_EMPTY);
}

static void reports_what_a_callback_throws(void)
{
    bool is_stopped = false;
    LkValue arguments[] = { js("20"), js("22") };
    ErrorArguments list = { arguments, 2 };
    CHECK(JSC__JSObject__callOrReport(js("((a, b) => a + b)"), ctx, LK_UNDEFINED, &list, &is_stopped) == js("42"));
    CHECK(!reports && !is_stopped);
    CHECK(JSC__JSObject__callOrReport(js("(() => { throw new RangeError('called') })"), ctx, LK_UNDEFINED, &list, &is_stopped) == LK_EMPTY);
    CHECK(reports == 1 && !is_stopped && JSC__JSValue__isException(reported, rt) && !JSGlobalObject__hasException(ctx));
    IS("reported.message", "called");
    CHECK(JSC__JSObject__callOrReport(js("stop"), ctx, LK_UNDEFINED, &list, &is_stopped) == LK_EMPTY);
    CHECK(reports == 1 && is_stopped && !JSGlobalObject__hasException(ctx));
    JSGlobalObject__clearTerminationException(ctx);
    CHECK(WebCore__reportException(ctx, js("new TypeError('unthrown')")) && reports == 2);
    IS("reported.name", "TypeError");
    js("throw 7");
    CHECK(WebCore__reportException(ctx, LK_EMPTY) && reports == 3 && !JSGlobalObject__hasException(ctx));
    IS("reported", "7");
    report_stops = true;
    CHECK(!WebCore__reportException(ctx, js("8")) && !JSGlobalObject__hasException(ctx));
    report_stops = false;
    JSGlobalObject__clearTerminationException(ctx);
}

static bool makes(LkValue error, const char *type, const char *message)
{
    give("made", error);
    char source[300];
    snprintf(source, sizeof(source), "made instanceof %s && made.constructor === %s && made.name === '%s'", type, type, type);
    return error != LK_EMPTY && holds(source) && js_is("made.message", message);
}

static void makes_errors_for_rust(void)
{
    BunString text = text_of("text");
    uint16_t wide[] = { 0x131, 0x20ac };
    BunString wide_text = wide_text_of(wide, 2);
    BunString empty = { .tag = LK_BUN_STRING_EMPTY };
    BunString dead = { .tag = LK_BUN_STRING_DEAD };
    CHECK(makes(BunString__toErrorInstance(&text, ctx, 0), "Error", "text"));
    CHECK(makes(BunString__toErrorInstance(&text, ctx, 1), "TypeError", "text"));
    CHECK(makes(BunString__toErrorInstance(&text, ctx, 2), "SyntaxError", "text"));
    CHECK(makes(BunString__toErrorInstance(&wide_text, ctx, 3), "RangeError", "\u0131\u20ac"));
    CHECK(makes(BunString__toErrorInstance(&empty, ctx, 0), "Error", ""));
    CHECK(makes(BunString__toErrorInstance(&dead, ctx, 0), "Error", "The error message exceeds the maximum string length"));
    CHECK(makes(JSGlobalObject__createOutOfMemoryError(ctx), "RangeError", "Out of memory"));
    CHECK(makes(JSC__createStackOverflowError(ctx), "RangeError", "Maximum call stack size exceeded."));
    CHECK(makes(WebCore__createNotEnoughArgumentsError(ctx), "TypeError", "Not enough arguments"));
    IS("made.code + flags(made, 'code')", "ERR_MISSING_ARGSwec");
    CHECK(makes(Bun__createCodeGenerationFromStringsError(ctx), "EvalError", "Code generation from strings disallowed for this context"));
    is_trimmed = true;
    give("made", Bun__createCodeGenerationFromStringsError(ctx));
    CHECK(holds("made.message.includes('removed by --trim')"));
    is_trimmed = false;
    JSGlobalObject__throwOutOfMemoryError(ctx);
    CHECK(threw("RangeError"));
    JSGlobalObject__throwStackOverflow(ctx);
    CHECK(threw("RangeError"));
    CHECK(takes(JSC__describeLimitOfHeap(), ""));
    CHECK(makes(JSC__createErrorForLimitOfHeap(ctx), "RangeError", "Out of memory"));
    JS_SetMemoryLimit(rt, 64 << 20);
    CHECK(takes(JSC__describeLimitOfHeap(), "the heap of this thread is limited to 64 MB"));
    CHECK(makes(JSC__createErrorForLimitOfHeap(ctx), "RangeError", "Out of memory: the heap of this thread is limited to 64 MB"));
    JS_SetMemoryLimit(rt, 0);
    LkValue errors[] = { js("1"), js("({ two: 2 })") };
    CHECK(makes(JSC__JSGlobalObject__createAggregateError(ctx, errors, 2, &text), "AggregateError", "text"));
    IS("[made.errors.length, made.errors[1].two, names(made), flags(made, 'errors')].join()", "2,2,message,cause,errors,w-c");
    CHECK(JSC__JSValue__isAggregateError(js("made"), ctx) && JSC__JSValue__isAggregateError(js("new (class A extends AggregateError {})([])"), ctx));
    CHECK(!JSC__JSValue__isAggregateError(js("new Error('')"), ctx) && !JSC__JSValue__isAggregateError(js("({})"), ctx) && !JSC__JSValue__isAggregateError(LK_NULL, ctx));
    CHECK(makes(JSC__JSGlobalObject__createAggregateErrorWithArray(ctx, js("globalThis.list = [3]"), &text, js("'why'")), "AggregateError", "text"));
    IS("[made.errors === list, made.cause].join()", "true,why");
    error_drop_bun_string(&text);
    error_drop_bun_string(&wide_text);
    js("made = list = undefined");
}

static LkValue makes_native(JSContext *context, LkCallFrame *frame)
{
    BunString text = text_of("inside");
    LkValue error = BunString__toErrorInstance(&text, context, 0);
    error_drop_bun_string(&text);
    return error;
}

static void a_native_error_has_the_stack_of_its_caller(void)
{
    give_function("native", makes_native);
    IS("(function caller() { return native() })().stack.replace(/:\\d+/g, '')", "Error: inside\n    at native (unknown)\n    at caller (test.js)\n    at test.js");
    js("native = undefined");
}

static LkValue reads_the_call_stack(JSContext *context, LkCallFrame *frame)
{
    return lk_own(context, lk_error_call_stack(context));
}

static void the_call_stack_is_that_of_the_callers(void)
{
    give_function("frames", reads_the_call_stack);
    IS("(function caller() { return frames() })().replace(/:\\d+/g, '')", "\n    at caller (test.js)\n    at test.js");
    IS("(() => { let calls = 0; Error.prepareStackTrace = () => { calls++; return 'mine' }; Error.stackTraceLimit = 0;"
       " const text = (function caller() { return frames() })().replace(/:\\d+/g, '');"
       " Error.prepareStackTrace = undefined; Error.stackTraceLimit = 10; return calls + text })()",
        "0\n    at caller (test.js)\n    at <anonymous> (test.js)\n    at test.js");
    IS("(function deep(n) { return n ? deep(n - 1) + '' : frames() })(30).split('at deep (').length - 1", "31");
    js("globalThis.seen = undefined;"
       "let release; const released = new Promise(resolve => { release = resolve });"
       "async function first() { await released }"
       "async function second(promise) { await promise }"
       "async function third() { await null; seen = frames() }"
       "second(first()).then(release); third().then(release)");
    jobs();
    IS("seen.replace(/:\\d+/g, '').startsWith('\\n    at third (test.js)\\n    at async first (test.js)\\n    at async second (test.js)')", "true");
    IS("seen.split('\\n').length < 12", "true");
    js("frames = undefined");
}

static void makes_system_errors(void)
{
    BunString empty = { .tag = LK_BUN_STRING_EMPTY };
    ErrorSystemError system = {
        .errno_ = -2,
        .code = text_of("ENOENT"),
        .message = text_of("no such file"),
        .path = text_of("/nope"),
        .syscall = text_of("open"),
        .hostname = empty,
        .fd = INT32_MIN,
        .dest = empty,
    };
    CHECK(makes(SystemError__toErrorInstance(&system, ctx), "Error", "no such file"));
    IS("[names(made), Object.keys(made), made.code, made.path, made.syscall, made.errno, flags(made, 'code'), flags(made, 'errno')].join(' ')",
        "message,code,path,syscall,errno code,path,syscall,errno ENOENT /nope open -2 we- we-");
    system.fd = 3;
    system.hostname = text_of("host");
    system.dest = text_of("/to");
    CHECK(makes(SystemError__toTypeErrorInstance(&system, ctx), "TypeError", "no such file"));
    IS("Object.keys(made) + made.fd + made.hostname + made.dest", "code,path,dest,fd,syscall,hostname,errno3host/to");
    give("made", SystemError__toErrorInstanceWithInfoObject(&system, ctx));
    IS("[made.name, made.message, made.code, Object.keys(made), JSON.stringify(made.info), flags(made, 'name'), flags(made, 'info')].join(' ')",
        "SystemError A system error occurred: open returned ENOENT (no such file) ERR_SYSTEM_ERROR info,syscall,errno {\"code\":\"ENOENT\",\"syscall\":\"open\",\"message\":\"no such file\",\"errno\":-2} w-c we-");
    BunString *texts[] = { &system.code, &system.message, &system.path, &system.syscall, &system.hostname, &system.dest };
    for (size_t i = 0; i < countof(texts); i++)
        error_drop_bun_string(texts[i]);
}

static void a_plain_object_is_captured_in_its_realm(void)
{
    JSContext *other = lk_context_create(rt, (void *)0x1234567890ull);
    lk_error_install(other);
    const char *source = "Error.prepareStackTrace = () => 'of its realm'; ({})";
    JSValue object = JS_Eval(other, source, strlen(source), "other.js", JS_EVAL_TYPE_GLOBAL);
    JSValue global_object = JS_GetGlobalObject(ctx);
    CHECK(!JS_IsException(object) && JS_SetPropertyStr(ctx, global_object, "foreign", object) >= 0);
    JS_FreeValue(ctx, global_object);
    IS("Error.captureStackTrace(foreign); foreign.stack", "of its realm");
    js("foreign = undefined");
    lk_context_destroy(other);
}

static void a_host_function_can_have_no_name_in_a_stack(void)
{
    JSValue host = lk_new_host_function(ctx, "hidden", 1, calls_its_argument, false);
    ((LkHostFunctionData *)JS_GetOpaque(host, lk_runtime(ctx)->host_function_class))->is_anonymous_in_stacks = true;
    give("host", lk_own(ctx, host));
    IS("host(() => new Error().stack.split('\\n')[2].trim())", "at anonymous (unknown)");
    js("host = undefined");
}

static void a_global_object_gets_no_stack(void)
{
    JSContext *other = lk_context_create(rt, (void *)0x1234567890ull);
    lk_error_install(other);
    JSValue theirs = JS_GetGlobalObject(other);
    JSValue global_object = JS_GetGlobalObject(ctx);
    CHECK(JS_SetPropertyStr(ctx, global_object, "theirs", theirs) >= 0);
    JS_FreeValue(ctx, global_object);
    IS("String([Error.captureStackTrace(globalThis), Object.hasOwn(globalThis, 'stack'), Error.captureStackTrace(theirs), Object.hasOwn(theirs, 'stack')])", ",false,,false");
    js("theirs = undefined");
    lk_context_destroy(other);
}

static void a_failed_allocation_can_be_caught(void)
{
    JS_SetMemoryLimit(rt, rt->malloc_state.malloc_size + (1 << 20));
    IS("(() => { try { new ArrayBuffer(1 << 24) } catch (e) { return e.name + ' ' + e.message } })()", "RangeError Out of memory");
    JS_SetMemoryLimit(rt, 0);
    js("globalThis.long = 'ab'.repeat(1 << 20)");
    const char *const searches[] = { "/(?:a|b)*c/.exec(long)", "/(?:a|b)*c/.test(long)", "long.match(/(?:a|b)*c/g)", "long.replace(/(?:a|b)*c/g, '')", "/(?:a|b)*c/g[Symbol.replace](long, '')" };
    for (size_t i = 0; i < countof(searches); i++) {
        char source[160];
        snprintf(source, sizeof(source), "(() => { try { %s } catch (e) { return e.name + ' ' + e.message } })()", searches[i]);
        JS_SetMemoryLimit(rt, rt->malloc_state.malloc_size + (1 << 20));
        IS(source, "RangeError Out of memory");
        JS_SetMemoryLimit(rt, 0);
    }
    js("delete globalThis.long");
}

static void makes_an_error_from_its_parts(void)
{
    LkValue message = js("'parts'"), file = js("'/a.js'"), stack = js("'the stack'");
    CHECK(makes(JSC__ErrorInstance__createFromParts(ctx, 5, message, 3, 4, file, stack), "TypeError", "parts"));
    IS("[names(made), made.line, made.column, made.sourceURL, made.stack].join(' ')", "message,line,column,sourceURL,stack 3 4 /a.js the stack");
    LkValue bare = JSC__ErrorInstance__createFromParts(ctx, 0, LK_EMPTY, 0, 0, LK_EMPTY, LK_EMPTY);
    give("made", bare);
    IS("(() => { try { throw made } catch {} return names(made) + made.stack })()", "undefined");
    JSC__ErrorInstance__putUnderAtom(bare, ctx, js("'added'"), js("9"));
    IS("made.added + flags(made, 'added')", "9wec");
    LkValue lazy = js("globalThis.made = new Error('lazy')");
    JSC__ErrorInstance__materialize(lazy, ctx);
    js("made.message = 'later'");
    IS("head(made)", "Error: lazy");
    js("Error.prepareStackTrace = () => { throw new RangeError('prepare') }");
    JSC__ErrorInstance__materialize(js("new Error('lazy')"), ctx);
    CHECK(threw("RangeError"));
    js("Error.prepareStackTrace = undefined");
    LkValue plain = js("globalThis.made = {}");
    JSC__JSObject__addErrorInfo(plain, ctx);
    IS("names(made) + made.stack", "stack");
}

static LkValue adds_error_info(JSContext *context, LkCallFrame *frame)
{
    JSC__JSObject__addErrorInfo(frame->argv[0], context);
    return LK_UNDEFINED;
}

static void an_object_gets_the_text_of_javascriptcore(void)
{
    give_function("addInfo", adds_error_info);
    IS("(function caller() { const o = {}; [1].map(() => addInfo(o)); return names(o) + ' ' + o.line + ' ' + o.sourceURL + ' ' + o.stack.replace(/:\\d+/g, '').replaceAll('\\n', '|') + flags(o, 'stack') })()",
        "line,column,sourceURL,stack 1 test.js addInfo@[native code]|@test.js|map@[native code]|caller@test.js|@test.jsw-c");
    js("(async function outer() { await (async function inner() { await 1; const o = {}; addInfo(o); globalThis.made = o.stack })() })()");
    jobs();
    IS("made.replace(/:\\d+/g, '').split('\\n').filter(line => line.startsWith('async ')).join('|')", "async outer@test.js");
    js("(async function outer() { await (async () => { await (async function inner() { await 1; const o = {}; addInfo(o); globalThis.made = o.stack })() })() })()");
    jobs();
    IS("made.replace(/:\\d+/g, '').split('\\n').slice(-3).join('|')", "inner@test.js|@test.js|async outer@test.js");
    js("addInfo = undefined");
}

typedef struct Holder {
    ErrorZigException exception;
    ErrorZigFrame frames[32];
    BunString lines[6];
    int32_t numbers[6];
} Holder;

static Holder *hold(void)
{
    BunString empty = { .tag = LK_BUN_STRING_EMPTY };
    Holder *holder = calloc(1, sizeof(*holder));
    ErrorZigException *exception = &holder->exception;
    exception->type = 255;
    exception->syscall = exception->system_code = exception->path = exception->name = exception->message = exception->browser_url = empty;
    exception->fd = -1;
    exception->stack = (ErrorZigTrace){ .source_lines = holder->lines, .source_line_numbers = holder->numbers, .source_lines_length = 6,
        .source_lines_to_collect = 6, .frames = holder->frames, .frames_capacity = 32 };
    for (int i = 0; i < 32; i++)
        holder->frames[i] = error_zig_frame_empty();
    for (int i = 0; i < 6; i++) {
        holder->lines[i] = empty;
        holder->numbers[i] = -1;
    }
    return holder;
}

static void drop(Holder *holder)
{
    BunString *texts[] = { &holder->exception.syscall, &holder->exception.system_code, &holder->exception.path, &holder->exception.name, &holder->exception.message };
    for (size_t i = 0; i < countof(texts); i++)
        error_drop_bun_string(texts[i]);
    for (int i = 0; i < 32; i++) {
        error_drop_bun_string(&holder->frames[i].function_name);
        error_drop_bun_string(&holder->frames[i].source_url);
    }
    for (int i = 0; i < 6; i++)
        error_drop_bun_string(&holder->lines[i]);
    free(holder);
}

static Holder *zig(LkValue value)
{
    Holder *holder = hold();
    JSC__JSValue__toZigException(value, ctx, &holder->exception);
    CHECK(!JS_HasException(ctx));
    return holder;
}

static void every_code_has_its_class(void)
{
    BunString text = text_of("coded");
    for (int i = 0; i < LK_ERROR_CODE_COUNT; i++) {
        size_t mark = lk_scope_open(runtime);
        LkValue error = Bun__createErrorWithCode(ctx, i, &text);
        CHECK(error != LK_EMPTY);
        give("made", error);
        IS("made.code", lk_error_codes[i].code);
        IS("made.name", lk_error_codes[i].name);
        lk_scope_close(runtime, mark);
    }
    give("made", Bun__createErrorWithCode(ctx, LK_ERR_OUT_OF_RANGE, &text));
    IS("[made instanceof RangeError, String(made), names(made), Object.keys(made).length].join(' ')", "true RangeError [ERR_OUT_OF_RANGE]: coded message 0");
    IS("(p => [names(p), flags(p, 'name'), flags(p, 'code'), flags(p, 'toString'), Object.getPrototypeOf(p) === RangeError.prototype].join(' '))(Object.getPrototypeOf(made))", "name,code,toString wec wec wec true");
    give("other", Bun__createErrorWithCode(ctx, LK_ERR_OUT_OF_RANGE, &text));
    CHECK(holds("Object.getPrototypeOf(other) === Object.getPrototypeOf(made)"));
    js("Object.setPrototypeOf(Object.getPrototypeOf(made), SyntaxError.prototype)");
    Holder *holder = zig(Bun__createErrorWithCode(ctx, LK_ERR_OUT_OF_RANGE, &text));
    CHECK(holder->exception.type == 2 && bun_equals(&holder->exception.system_code, "ERR_OUT_OF_RANGE"));
    drop(holder);
    js("Object.setPrototypeOf(Object.getPrototypeOf(made), RangeError.prototype)");
    error_drop_bun_string(&text);
    CHECK(js("made.toString.call({ name: Symbol() })") == LK_EMPTY);
    CHECK(threw("TypeError"));
    CHECK(js("made.toString.call(undefined)") == LK_EMPTY);
    CHECK(threw("TypeError"));
    js("made = other = undefined");
    give("made", lk_own(ctx, lk_error_with_code(ctx, "ERR_INVALID_THIS", "this")));
    IS("[made, made instanceof TypeError, Object.hasOwn(made, 'code')].join()", "TypeError [ERR_INVALID_THIS]: this,true,false");
    give("made", lk_own(ctx, lk_error_with_code(ctx, "OWN_CODE", "own")));
    IS("[made, made.code].join()", "Error: own,OWN_CODE");
}

static bool in_message(const char *value, const char *expected)
{
    JSValue text = lk_error_inspected(ctx, js(value));
    if (JS_IsException(text))
        return false;
    give("in_message", lk_own(ctx, text));
    return js_is("in_message", expected);
}

static bool describes(const char *value, const char *expected)
{
    return takes(Bun__ErrorCode__determineSpecificType(ctx, js(value)), expected);
}

static bool inspects(const char *value, const char *expected)
{
    return takes(Bun__ErrorCode__inspectForErrorMessage(ctx, js(value)), expected);
}

static bool describes_range(const char *value, const char *expected)
{
    return takes(Bun__ErrorCode__inspectForOutOfRangeMessage(ctx, js(value)), expected);
}

static void describes_what_is_out_of_range(void)
{
    CHECK(describes_range("4294967296", "4294967296") && describes_range("4294967297", "4_294_967_297"));
    CHECK(describes_range("-123456789012", "-123_456_789_012") && describes_range("1.5", "1.5") && describes_range("NaN", "NaN"));
    CHECK(describes_range("4294967296n", "4294967296n") && describes_range("4294967297n", "4_294_967_297n"));
    CHECK(describes_range("'text'", "text") && describes_range("-0", "-0"));
}

static void describes_values_as_node_does(void)
{
    CHECK(describes("null", "null") && describes("undefined", "undefined"));
    CHECK(describes("1.5", "type number (1.5)") && describes("NaN", "type number (NaN)") && describes("-Infinity", "type number (-Infinity)"));
    CHECK(describes("true", "type boolean (true)") && describes("10n", "type bigint (10n)") && describes("2n ** 70n", "type bigint (1180591620717411303424n)"));
    CHECK(describes("Symbol('q')", "type symbol (Symbol(q))") && describes("Symbol()", "type symbol (Symbol())"));
    CHECK(describes("(function named() {})", "function named") && describes("(() => {})", "function ") && describes("Map", "function Map"));
    CHECK(describes("'short'", "type string ('short')") && describes("\"it's \\\"q\\\"\"", "type string (\"it's \\\"q\\\"\")"));
    CHECK(describes("'a'.repeat(28)", "type string ('aaaaaaaaaaaaaaaaaaaaaaaaaaaa')") && describes("'a'.repeat(29)", "type string ('aaaaaaaaaaaaaaaaaaaaaaaaa...')"));
    CHECK(describes("new Map", "an instance of Map") && describes("[]", "an instance of Array") && describes("({ constructor: { name: 5 } })", "an instance of 5"));
    CHECK(describes("Object.assign(Object.create(null), { a: 1 })", "{\"a\":1}"));
    CHECK(takes(Bun__ErrorCode__determineSpecificType(ctx, js("({ get constructor() { throw new RangeError('c') } })")), ""));
    CHECK(threw("RangeError"));
    CHECK(takes(Bun__ErrorCode__determineSpecificType(ctx, js("({ __proto__: null, toJSON() { throw new RangeError('j') } })")), ""));
    CHECK(threw("RangeError"));
    CHECK(inspects("'it'", "'it'") && inspects("\"it's\"", "\"it's\"") && inspects("'a\\n\\t\\b\\f\\r\\\\\\x01\\x7f\\x9f'", "'a\\n\\t\\b\\f\\r\\\\\\x01\\x7f\\x9f'"));
    CHECK(inspects("\"'\\\"\"", "\"'\\\"\"") && inspects("-0", "-0") && inspects("null", "null") && inspects("({ a: 1 })", "{\"a\":1}"));
    CHECK(inspects("Symbol()", "symbol") && inspects("Symbol('s')", "Symbol(s)") && inspects("(function f() {})", "[Function: f]") && inspects("(() => {})", "[Function (anonymous)]"));
}

static void make_error(const char *code, int number)
{
    give(code, LK_NUMBER | (uint32_t)number);
}

static void inspects_a_value_for_a_message(void)
{
    CHECK(in_message("(function named() {})", "[Function: named]") && in_message("(() => {})", "[Function (anonymous)]"));
    CHECK(in_message("(function throws() {})", "[Function: throws]"));
    js("var custom = Symbol.for('nodejs.util.inspect.custom'); var asked = 0;"
       "var shy = function shy() {}; shy[custom] = () => { asked++; throw new RangeError('asked') };");
    CHECK(in_message("shy", "[Function: shy]"));
    CHECK(holds("asked === 0"));
    CHECK(in_message("'it\\'s'", "it's") && in_message("'\\u0142'", "\u0142"));
    CHECK(in_message("Symbol('s')", "Symbol(s)") && in_message("Symbol()", "symbol"));
    CHECK(in_message("5", "5") && in_message("-0", "0") && in_message("null", "null") && in_message("true", "true"));
    CHECK(in_message("({ a: 1 })", "{\"a\":1}"));
    JSValue text = lk_error_inspected(ctx, js("({ toJSON() { throw new RangeError('inspection') } })"));
    CHECK(JS_IsException(text));
    CHECK(threw("RangeError"));
}

static void writes_the_messages_of_node(void)
{
#define CODE(name) make_error(#name, LK_##name)
    CODE(ERR_INVALID_ARG_TYPE); CODE(ERR_INVALID_ARG_VALUE); CODE(ERR_INVALID_ARG_VALUE_RangeError); CODE(ERR_OUT_OF_RANGE); CODE(ERR_MISSING_ARGS);
    CODE(ERR_INVALID_RETURN_VALUE); CODE(ERR_INVALID_MIME_SYNTAX); CODE(ERR_INVALID_ADDRESS_FAMILY); CODE(ERR_UNHANDLED_ERROR); CODE(ERR_BUFFER_OUT_OF_BOUNDS);
    CODE(ERR_TLS_CERT_ALTNAME_INVALID); CODE(ERR_INVALID_URL); CODE(ERR_INVALID_CHAR); CODE(ERR_VM_MODULE_LINK_FAILURE); CODE(ERR_SSL_NO_CIPHER_MATCH);
    CODE(ERR_INSPECTOR_ALREADY_ACTIVATED); CODE(ERR_INVALID_PROTOCOL); CODE(ERR_STREAM_DESTROYED); CODE(ERR_IPC_CHANNEL_CLOSED); CODE(ERR_ASSERTION);
    CODE(ERR_UNKNOWN_ENCODING); CODE(ERR_OPERATION_FAILED); CODE(ERR_INVALID_IP_ADDRESS); CODE(ERR_ZIP_NOT_WRITABLE);
#undef CODE
    js("globalThis.m = (...a) => makeError(...a).message");
    IS("m(ERR_INVALID_ARG_TYPE, 'size', 'number', 'x')", "The \"size\" argument must be of type number. Received type string ('x')");
    IS("m(ERR_INVALID_ARG_TYPE, 'options.size', 'number', 1)", "The \"options.size\" property must be of type number. Received type number (1)");
    IS("m(ERR_INVALID_ARG_TYPE, 'first argument', 'Array of unique strings', null)", "The first argument must be an Array of unique strings. Received null");
    IS("m(ERR_INVALID_ARG_TYPE, 'a', 'string, Buffer, or URL', 1)", "The \"a\" argument must be of type string, Buffer, or URL. Received type number (1)");
    IS("m(ERR_INVALID_ARG_TYPE, 'a', ['string', 'Buffer', 'URL'], 1)", "The \"a\" argument must be of type string or an instance of Buffer or URL. Received type number (1)");
    IS("m(ERR_INVALID_ARG_TYPE, 'a', ['Function', 'string', 'bigint', 'number'], 1)", "The \"a\" argument must be one of type function, string, bigint, or number. Received type number (1)");
    IS("m(ERR_INVALID_ARG_TYPE, 'a', ['Object', 'A', 'B'], 1)", "The \"a\" argument must be an instance of A, B, or Object. Received type number (1)");
    IS("m(ERR_INVALID_ARG_TYPE, 'a', ['object', 'an iterable'], 1)", "The \"a\" argument must be of type object or an iterable. Received type number (1)");
    IS("m(ERR_INVALID_ARG_TYPE, 'a', ['Any Thing'], 1)", "The \"a\" argument must be an Any Thing. Received type number (1)");
    IS("m(ERR_INVALID_ARG_TYPE, 'a', ['x y', 'z w'], 1)", "The \"a\" argument must be one of x y or z w. Received type number (1)");
    IS("m(ERR_INVALID_ARG_VALUE, 'a', 'v')", "The argument 'a' is invalid. Received 'v'");
    IS("m(ERR_INVALID_ARG_VALUE, 'a.b', 'v', 'must be w')", "The property 'a.b' must be w. Received 'v'");
    IS("makeError(ERR_INVALID_ARG_VALUE_RangeError, 'a', 1).name", "RangeError");
    IS("m(ERR_OUT_OF_RANGE, 'n', '>= 0', 4294967297)", "The value of \"n\" is out of range. It must be >= 0. Received 4_294_967_297");
    IS("m(ERR_OUT_OF_RANGE, 'n', '>= 0', 4294967296)", "The value of \"n\" is out of range. It must be >= 0. Received 4294967296");
    IS("m(ERR_OUT_OF_RANGE, 'n', '>= 0', -5000000000)", "The value of \"n\" is out of range. It must be >= 0. Received -5_000_000_000");
    IS("m(ERR_OUT_OF_RANGE, 'n', '>= 0', 2n ** 64n)", "The value of \"n\" is out of range. It must be >= 0. Received 18_446_744_073_709_551_616n");
    IS("m(ERR_OUT_OF_RANGE, 'n', '>= 0', 4294967296n)", "The value of \"n\" is out of range. It must be >= 0. Received 4294967296n");
    IS("m(ERR_OUT_OF_RANGE, 'n', '>= 0', -0)", "The value of \"n\" is out of range. It must be >= 0. Received -0");
    IS("m(ERR_MISSING_ARGS, 'a')", "The \"a\" argument must be specified");
    IS("m(ERR_MISSING_ARGS, ['a', 'b', 'c'])", "The \"a\" or \"b\" or \"c\" argument must be specified");
    IS("m(ERR_MISSING_ARGS, 'a', 'b')", "The \"a\" and \"b\" arguments must be specified");
    IS("m(ERR_MISSING_ARGS, 'a', 'b', 'c')", "The \"a\", \"b\", and \"c\" arguments must be specified");
    IS("m(ERR_INVALID_RETURN_VALUE, 'a stream', 'body', 1)", "Expected a stream to be returned from the \"body\" function but got type number (1).");
    IS("(e => [e.message, e.host, e.port].join())(makeError(ERR_INVALID_ADDRESS_FAMILY, 5, '::1', 80))", "Invalid address family: 5 ::1:80,::1,80");
    IS("m(ERR_UNHANDLED_ERROR) + m(ERR_UNHANDLED_ERROR, 'x')", "Unhandled error.Unhandled error. (x)");
    IS("m(ERR_BUFFER_OUT_OF_BOUNDS) + m(ERR_BUFFER_OUT_OF_BOUNDS, 'o')", "Attempt to access memory outside buffer bounds\"o\" is outside of buffer bounds");
    IS("(e => [e.message, Object.keys(e), e.reason, e.host, e.cert].join())(makeError(ERR_TLS_CERT_ALTNAME_INVALID, 'r', 'h', 'c'))", "Hostname/IP does not match certificate's altnames: r,reason,host,cert,r,h,c");
    IS("(e => [e.message, Object.keys(e), e.input].join())(makeError(ERR_INVALID_URL, 'i', null))", "Invalid URL,input,i");
    IS("(e => [e.base, e.input].join())(makeError(ERR_INVALID_URL, 'i', 'b'))", "b,i");
    IS("m(ERR_INVALID_CHAR, 'h') + m(ERR_INVALID_CHAR, 'h', 'n')", "Invalid character in hInvalid character in h [\"n\"]");
    IS("(e => [e.message, e.cause].join())(makeError(ERR_VM_MODULE_LINK_FAILURE, 'l', 'c'))", "l,c");
    IS("(e => [e.message, e.reason, e.library].join())(makeError(ERR_SSL_NO_CIPHER_MATCH))", "No cipher match,no cipher match,SSL routines");
    IS("m(ERR_INSPECTOR_ALREADY_ACTIVATED, 'z') + m(ERR_INSPECTOR_ALREADY_ACTIVATED).slice(0, 12)", "zInspector is");
    IS("m(ERR_INVALID_PROTOCOL, 'a:', 'b:')", "Protocol \"a:\" not supported. Expected \"b:\"");
    IS("m(ERR_STREAM_DESTROYED, 'write') + m(ERR_IPC_CHANNEL_CLOSED, 'unused')", "Cannot call write after a stream was destroyedChannel closed");
    IS("m(ERR_ASSERTION, 'own \\u20ac')", "own \u20ac");
    IS("m(ERR_UNKNOWN_ENCODING, 'e') + m(ERR_OPERATION_FAILED, 1) + m(ERR_INVALID_IP_ADDRESS, 'i') + m(ERR_ZIP_NOT_WRITABLE)", "Unknown encoding: eOperation failed: 1Invalid IP address: ithis archive was not opened for writing");
    CHECK(js("makeError(ERR_INVALID_MIME_SYNTAX, 'type', 'x', 3)") == LK_EMPTY);
    CHECK(threw("TypeError") && js_is("thrown.message", "The MIME syntax for a type in \"x\" is invalid at 3"));
    CHECK(js("makeError(ERR_INVALID_MIME_SYNTAX, 'type', 'x', -1)") == LK_EMPTY);
    CHECK(threw("TypeError") && js_is("thrown.message", "The MIME syntax for a type in \"x\" is invalid"));
    CHECK(js("makeError()") == LK_EMPTY && threw("TypeError"));
    CHECK(js("makeError(100000)") == LK_EMPTY && threw("TypeError"));
    CHECK(js("makeError(ERR_ASSERTION, Symbol())") == LK_EMPTY && threw("TypeError"));
    CHECK(js("makeError(ERR_INVALID_ARG_TYPE, 'a', [{ toString() { throw new RangeError('t') } }], 1)") == LK_EMPTY && threw("RangeError"));
    IS("(() => { try { return m(ERR_INVALID_PROTOCOL, 'a'.repeat(2 ** 30 - 1), 'b') } catch (e) { return 'threw' } })()", "Out of memory");
}

static void makes_abort_errors(void)
{
    IS("(e => [e.name, e.code, e.message, names(e)].join())(makeAbort())", "AbortError,ABORT_ERR,The operation was aborted,message,originalLine,originalColumn,line,column,sourceURL,stack");
    IS("(e => [e.message, e.cause, flags(e, 'cause')].join())(makeAbort('m', { cause: 5 }))", "m,5,w-c");
    IS("makeAbort(undefined, {}).message", "The operation was aborted");
    IS("makeAbort('m', { get cause() { throw new RangeError('getter') } }).message", "getter");
    CHECK(js("makeAbort('m', 'options')") == LK_EMPTY);
    CHECK(threw("TypeError") && js_is("thrown.message + thrown.code", "The \"options\" argument must be of type object. Received type string ('options')ERR_INVALID_ARG_TYPE"));
    give("made", Bun__wrapAbortError(ctx, LK_UNDEFINED));
    IS("[made.name, 'cause' in made].join()", "AbortError,false");
    give("made", Bun__wrapAbortError(ctx, js("null")));
    IS("[made.name, made.cause, 'cause' in made].join()", "AbortError,,true");
    js("made = undefined");
}

static Holder *zig_thrown(const char *file, const char *source)
{
    CHECK(run(file, source) == LK_EMPTY);
    LkValue cell = JSGlobalObject__tryTakeException(ctx);
    give("cellValue", lk_exception_value(cell));
    return zig(cell);
}

static bool frame_is(const Holder *holder, int i, const char *function, const char *file, int line, uint8_t type)
{
    const ErrorZigFrame *frame = &holder->frames[i];
    bool result = i < holder->exception.stack.frames_length && bun_equals(&frame->function_name, function) && bun_equals(&frame->source_url, file)
        && frame->position.line == line - 1 && frame->code_type == type;
    if (!result)
        printf("     line %d, type %d, of %d frames\n", frame->position.line + 1, frame->code_type, holder->exception.stack.frames_length);
    return result;
}

static void prints_a_construction_where_new_is(void)
{
    Holder *holder = zig(js("(() => { try { new   Map(5) } catch (e) { return e } })()"));
    CHECK(frame_is(holder, 0, "", "test.js", 1, 3) && holder->frames[0].position.column == 15);
    drop(holder);
    holder = zig(js("(() => { try { new   Map(...[5]) } catch (e) { e.stack; return e } })()"));
    CHECK(holder->frames[1].position.column == 21);
    drop(holder);
    holder = zig(js("(() => { try { new   Map(...[5]) } catch (e) { return e } })()"));
    CHECK(holder->frames[0].position.column == 15);
    drop(holder);
}

static void an_error_of_a_class_begins_where_new_is(void)
{
    js("globalThis.Implicit = class Implicit extends Error {}; globalThis.Explicit = class Explicit extends Implicit { constructor(m) { super(m) } };"
       "globalThis.Last = class Last extends Explicit {}; globalThis.Typed = class Typed extends TypeError {}; globalThis.Bad = class Bad extends Map {};"
       "globalThis.Holder = class Holder { constructor() { this.e = new Error('h') } }; globalThis.Sub = class Sub extends Holder {};"
       "globalThis.Inner = class Inner extends Error { constructor() { super(); this.e = new Error('i') } };"
       "globalThis.top = error => error.stack.split('\\n').slice(1, 4).map(line => /at (.*?) \\((.*)\\)/.exec(line)).filter(Boolean).map(x => x[1] + ' ' + x[2].replace(/js:.*/, 'js')).join()");
    IS("top((function made() { return new Implicit('a') })())", "made test.js");
    IS("top((function made() { return new Last('a') })())", "made test.js");
    IS("top((function made() { return Reflect.construct(Implicit, ['a']) })())", "made test.js");
    IS("top((function made() { return new Inner().e })())", "new Inner test.js,made test.js");
    IS("top((function made() { return new Typed('a') })())", "new Typed unknown:1:28,made test.js");
    IS("top((function made() { return new Sub().e })())", "new Holder test.js,new Sub unknown:1:28,made test.js");
    IS("top((function made() { try { new Bad(5) } catch (e) { return e } })())", "Map native,new Bad unknown:1:28,made test.js");
    IS("top((function made() { try { (class Plain {})() } catch (e) { return e } })())", "Plain unknown:1:11,made test.js");
    IS("top((function made() { return new Error('a') })())", "made test.js");
    IS("top((() => { function Old() { this.e = new Error('o') } Old.prototype = Error.prototype; return (function made() { return new Old().e })() })())", "new Old test.js,made test.js,<anonymous> test.js");
    js("for (const name of ['Implicit', 'Explicit', 'Last', 'Typed', 'Bad', 'Holder', 'Sub', 'Inner', 'top']) delete globalThis[name]");
}

static void describes_an_error_for_rust(void)
{
    Holder *holder = zig(js("globalThis.kept = Object.assign((function maker() { return [1].map(() => new TypeError('m'))[0] })(), { code: 'C', syscall: 'open', path: '/p', fd: 4, errno: -2 })"));
    ErrorZigException *e = &holder->exception;
    CHECK(e->type == 5 && bun_equals(&e->name, "TypeError") && bun_equals(&e->message, "m"));
    CHECK(bun_equals(&e->system_code, "C") && bun_equals(&e->syscall, "open") && bun_equals(&e->path, "/p") && e->fd == 4 && e->errno_ == -2 && !e->remapped);
    CHECK(e->stack.frames_source == ERROR_FRAMES_OF_ERROR && e->stack.frames_length == 3);
    CHECK(frame_is(holder, 0, "", "test.js", 1, 3) && frame_is(holder, 1, "maker", "test.js", 1, 3) && frame_is(holder, 2, "", "test.js", 1, 4));
    CHECK(holder->frames[1].index == 2 && holder->frames[0].position.column > 0 && !holder->frames[0].remapped);
    drop(holder);
    IS("head(kept)", "TypeError: m");
    holder = zig(js("kept"));
    CHECK(holder->exception.remapped && holder->exception.stack.frames_length == 4 && holder->frames[0].remapped && holder->frames[0].index == -1);
    CHECK(frame_is(holder, 2, "maker", "test.js", 1, 3) && frame_is(holder, 3, "", "test.js", 1, 4));
    drop(holder);
    js("kept = undefined");
    const struct { const char *source; int type; } types[] = {
        { "new Error('')", 0 }, { "new EvalError('')", 1 }, { "new RangeError('')", 2 }, { "new ReferenceError('')", 3 }, { "new SyntaxError('')", 4 },
        { "new URIError('')", 6 }, { "new AggregateError([])", 7 }, { "new (class A extends RangeError {})('')", 2 },
        { "(() => { try { (function f() { f() })() } catch (e) { e.message = 'changed'; return e } })()", 253 },
        { "(() => { try { (function f() { f() })() } catch (e) { e.stack; return e } })()", 253 },
        { "new RangeError('Maximum call stack size exceeded.')", 2 }, { "new RangeError('Out of memory')", 2 }, { "new InternalError('out of memory')", 0 },
        { "Object.setPrototypeOf(new AggregateError([]), null)", 7 }, { "Object.setPrototypeOf(new Error(''), AggregateError.prototype)", 0 },
        { "(() => { Error.stackTraceLimit = 0; const e = new TypeError(''); Error.stackTraceLimit = 10; return Object.setPrototypeOf(e, null) })()", 5 },
    };
    for (size_t i = 0; i < countof(types); i++) {
        size_t mark = lk_scope_open(runtime);
        holder = zig(js(types[i].source));
        CHECK(holder->exception.type == types[i].type);
        drop(holder);
        lk_scope_close(runtime, mark);
    }
    holder = zig(JSGlobalObject__createOutOfMemoryError(ctx));
    CHECK(holder->exception.type == 8);
    drop(holder);
    holder = zig(JSC__createStackOverflowError(ctx));
    CHECK(holder->exception.type == 253);
    drop(holder);
    CHECK(JSC__JSValue__isAggregateError(js("Object.setPrototypeOf(new AggregateError([]), null)"), ctx));
    CHECK(!JSC__JSValue__isAggregateError(js("Object.setPrototypeOf(new Error(''), AggregateError.prototype)"), ctx));
    holder = zig(js("Object.defineProperties(new Error('m'), { message: { get() { return 'read' } }, code: { get() { return 'unread' } } })"));
    CHECK(bun_equals(&holder->exception.message, "read") && bun_equals(&holder->exception.system_code, ""));
    drop(holder);
    holder = zig(js("Object.defineProperties(new Error('m'), { message: { get() { throw 1 } } })"));
    CHECK(bun_equals(&holder->exception.message, "") && bun_equals(&holder->exception.name, "Error"));
    drop(holder);
    holder = zig(LK_EMPTY);
    CHECK(bun_equals(&holder->exception.message, "Unknown error") && bun_equals(&holder->exception.name, "Error") && holder->exception.type == 0);
    drop(holder);
}

static void code_types_and_async_frames_reach_rust(void)
{
    js("globalThis.kept = undefined; class K { constructor() { kept = new Error('k') } } new K()");
    Holder *holder = zig(js("kept"));
    CHECK(frame_is(holder, 0, "K", "test.js", 1, 6) && !holder->frames[0].is_async);
    drop(holder);
    js("eval('kept = new Error(1)')");
    holder = zig(js("kept"));
    CHECK(frame_is(holder, 0, "", "<input>", 1, 1));
    drop(holder);
    js("(async function inner() { await null; kept = new Error('a') })().then(() => {})");
    js("(async function outer() { await (async function inner() { await null; kept = new Error('a') })() })()");
    jobs();
    holder = zig(js("kept"));
    CHECK(frame_is(holder, 0, "inner", "test.js", 1, 3) && frame_is(holder, 1, "outer", "test.js", 1, 3) && !holder->frames[0].is_async && holder->frames[1].is_async);
    drop(holder);
    const char *module = "kept = new Error('module')";
    LkValue result = lk_own(ctx, JS_Eval(ctx, module, strlen(module), "/module.js", JS_EVAL_TYPE_MODULE));
    CHECK(result != LK_EMPTY);
    holder = zig(js("kept"));
    CHECK(frame_is(holder, 0, "", "/module.js", 1, 2));
    drop(holder);
    js("kept = undefined");
    static const char *const names[][2] = { { "/queried.js?x=1", "/queried.js" }, { "queried.js?x=1", "queried.js?x=1" } };
    for (int k = 0; k < 2; k++) {
        lk_own(ctx, JS_Eval(ctx, module, strlen(module), names[k][0], JS_EVAL_TYPE_MODULE));
        jobs();
        IS("kept.sourceURL", names[k][1]);
    }
    const char *script = "new Error('script').sourceURL";
    LkValue url = lk_own(ctx, JS_Eval(ctx, script, strlen(script), "/script.js?x=1", JS_EVAL_TYPE_GLOBAL));
    give("url", url);
    IS("url", "/script.js?x=1");
}

static void frames_are_read_from_the_text_of_a_stack(void)
{
    js("globalThis.withStack = s => { const e = new Error('m'); e.stack = s; return e }");
    Holder *holder = zig(js("withStack('Error: m\\n    at f (/a (b)/c.js:3:4)\\n    at async g (/d.js:5:6)\\n    at new K (C:\\\\x.js:7:8)\\n    at /e.js:9:10\\n    at async /e.js:11:12\\n    at <anonymous> (node:fs)\\n    at h (/i.js:13)\\n    at unknown\\n    at nothing here\\n    at z (/z.js:1:1)')"));
    CHECK(holder->exception.stack.frames_length == 8 && holder->exception.remapped);
    CHECK(frame_is(holder, 0, "f", "/a (b)/c.js", 3, 3) && holder->frames[0].position.column == 3);
    CHECK(frame_is(holder, 1, "g", "/d.js", 5, 3) && holder->frames[1].is_async);
    CHECK(frame_is(holder, 2, "K", "C:\\x.js", 7, 6) && frame_is(holder, 3, "", "/e.js", 9, 4) && !holder->frames[3].is_async);
    CHECK(frame_is(holder, 4, "", "/e.js", 11, 4) && holder->frames[4].is_async);
    CHECK(frame_is(holder, 5, "", "node:fs", 1, 3) && frame_is(holder, 6, "h", "/i.js", 13, 3) && frame_is(holder, 7, "", "unknown", 1, 0));
    drop(holder);
    holder = zig(js("withStack('\\u20ac\\n    at \\u20acf (/\\u20ac.js:3:4)')"));
    CHECK(holder->exception.stack.frames_length == 1 && holder->frames[0].function_name.impl.wtf->length == 2 && holder->frames[0].position.line == 2);
    drop(holder);
    holder = zig(js("(() => { const e = withStack(); e.sourceURL = '/s.js'; e.line = 5; e.column = 6; e.lineText = 'the line'; return e })()"));
    CHECK(frame_is(holder, 0, "", "/s.js", 5, 0) && holder->frames[0].position.column == 5 && bun_equals(&holder->lines[0], "the line") && holder->numbers[0] == 4);
    CHECK(holder->exception.stack.source_lines_length == 1 && holder->exception.remapped);
    drop(holder);
    holder = zig(js("(() => { const e = new Error('self'); e.stack = e; return e })()"));
    CHECK(holder->exception.stack.frames_length == 0);
    drop(holder);
}

static void describes_what_is_no_error(void)
{
    Holder *holder = zig_thrown("test.js", "(function thrower() { throw { name: 'TypeError', message: 'like' } })()");
    CHECK(holder->exception.type == 5 && bun_equals(&holder->exception.name, "TypeError") && bun_equals(&holder->exception.message, "like"));
    CHECK(holder->exception.stack.frames_source == ERROR_FRAMES_OF_THROW && frame_is(holder, 0, "thrower", "test.js", 1, 3));
    drop(holder);
    holder = zig_thrown("test.js", "(function thrower() { throw 5 })()");
    CHECK(bun_equals(&holder->exception.message, "5") && frame_is(holder, 0, "thrower", "test.js", 1, 3) && holder->exception.stack.frames_length == 2);
    drop(holder);
    holder = zig(js("({ sourceURL: '/b.js', line: 3, originalLine: 8 })"));
    CHECK(frame_is(holder, 0, "", "/b.js", 8, 0));
    drop(holder);
    holder = zig(js("Symbol('sym')"));
    CHECK(bun_equals(&holder->exception.message, "sym"));
    drop(holder);
    holder = zig(js("Symbol()"));
    CHECK(bun_equals(&holder->exception.message, ""));
    drop(holder);
    holder = zig(js("({ sourceURL: '/b.js', line: -2147483648 })"));
    CHECK(holder->frames[0].position.line == -1);
    drop(holder);
    holder = zig(js("({ get name() { throw 1 }, get message() { throw 2 }, get sourceURL() { throw 3 }, get line() { throw 4 } })"));
    CHECK(holder->exception.type == 255 && holder->exception.stack.frames_length == 0);
    drop(holder);
    holder = zig(js("({ message: 5, name: 5 })"));
    CHECK(bun_equals(&holder->exception.message, "") && bun_equals(&holder->exception.name, ""));
    drop(holder);
}

static void an_uncaught_error_shows_where_it_was_made_and_thrown(void)
{
    Holder *holder = zig_thrown("test.js", "(function maker() {\nthrow new Error('here') })()");
    CHECK(holder->exception.stack.frames_source == ERROR_FRAMES_OF_THROW && holder->exception.stack.frames_length == 2 && frame_is(holder, 0, "maker", "test.js", 2, 3));
    drop(holder);
    js("globalThis.kept = (function maker() { return new Error('kept') })()");
    holder = zig_thrown("/thrower.js", "(function thrower() {\nthrow kept })()");
    CHECK(holder->exception.stack.frames_source == ERROR_FRAMES_OF_ERROR && holder->exception.stack.frames_length == 4);
    CHECK(frame_is(holder, 0, "maker", "test.js", 1, 3) && !holder->frames[1].is_of_throw && frame_is(holder, 2, "thrower", "/thrower.js", 2, 3) && holder->frames[2].is_of_throw);
    drop(holder);
    CHECK(run("/thrower.js", "(function thrower() {\nthrow kept })()") == LK_EMPTY);
    LkValue cell = JSGlobalObject__tryTakeException(ctx);
    holder = zig(cell);
    ZigException__collectSourceLines(cell, ctx, &holder->exception);
    CHECK(frame_is(holder, 0, "maker", "test.js", 1, 3) && frame_is(holder, 2, "thrower", "/thrower.js", 2, 3) && holder->frames[2].index == -1);
    drop(holder);
    js("kept.stack");
    holder = zig_thrown("/thrower.js", "(function thrower() {\nthrow kept })()");
    CHECK(holder->exception.remapped && holder->exception.stack.frames_length == 4 && frame_is(holder, 0, "maker", "test.js", 1, 3) && holder->frames[2].is_of_throw);
    drop(holder);
    holder = zig_thrown("node:thing", "(function thrower() {\nthrow kept })()");
    CHECK(holder->exception.stack.frames_length == 2);
    drop(holder);
    holder = zig_thrown("native", "(function thrower() {\nthrow kept })()");
    CHECK(holder->exception.stack.frames_length == 2);
    drop(holder);
    holder = zig_thrown("test.js", "(function outer() { const e = (function helper() { return new Error('made further down') })(); throw e })()");
    CHECK(holder->exception.stack.frames_length == 3 && frame_is(holder, 0, "helper", "test.js", 1, 3) && !holder->frames[2].is_of_throw);
    drop(holder);
    holder = zig_thrown("test.js", "(function reader() { const e = new Error('read'); e.stack; throw e })()");
    CHECK(holder->exception.stack.frames_source == ERROR_FRAMES_OF_THROW && holder->exception.stack.frames_length == 2 && !holder->exception.remapped);
    drop(holder);
    js("kept = cellValue = undefined");
}

/// Where `bun test`, and a timer nobody catches for, say that an error comes from: the end of what is thrown. The numbers are those of the stock Bun.
static void a_throw_is_at_the_end_of_its_value(void)
{
    static const struct {
        const char *text;
        int line, column;
    } throws[] = {
        { "throw new Error('here')", 1, 32 },
        { "throw new Error", 1, 24 },
        { "throw (new Error('here'))", 1, 34 },
        { "throw new Error('a').stack && new Error('b') ;", 1, 53 },
        { "const error = new Error('kept'); throw error;", 1, 53 },
        { "const error = new Error('kept'); throw 1 ? error : null", 1, 64 },
        { "const error = new Error('kept'); throw 0 ? null : error", 1, 64 },
        { "const error = new Error('kept'); throw null ?? error", 1, 61 },
        { "throw new Error('x' +\n  'y'\n );", 3, 3 },
        { "throw Object.assign(new Error('x'), { a: 1 })", 1, 54 },
        { "try { throw new Error('x') } finally { Math.max(1) }", 1, 35 },
        { "try { throw new Error('x') } catch (e) { throw e }", 1, 57 },
        { "if (1) throw new Error('x')\n else Math.max(2)", 1, 36 },
        { "for (;;) switch (1) { case 1: throw new Error('x') }", 1, 59 },
        { "throw { message: 1 }", 1, 29 },
        { "throw 5", 1, 16 },
        { "throw `a\nb`\n", 2, 3 },
        { "throw {\n a: 1\n}\n", 3, 2 },
        { "throw 5 // c\n", 1, 16 },
        { "throw /* é */ 'é€' ;", 1, 27 },
        { "throw 'é'\n\n", 1, 18 },
        { "try { throw (() => { throw 1 })() } catch (e) { throw [e\n, 2] }", 2, 5 },
        { "throw new\n Error\n(1)\n/* a\n b */", 3, 4 },
    };
    for (size_t i = 0; i < countof(throws); i++) {
        char source[256];
        snprintf(source, sizeof(source), "(() => {%s})()", throws[i].text);
        Holder *holder = zig_thrown("test.js", source);
        const ErrorZigFrame *frame = &holder->frames[0];
        CHECK(holder->exception.stack.frames_length && frame->position.line == throws[i].line - 1 && frame->position.column == throws[i].column - 1);
        if (frame->position.column != throws[i].column - 1)
            printf("     column %d of %s\n", frame->position.column, source);
        drop(holder);
    }
    CHECK(holds("(() => { try { const e = new Error('x');\n throw e } catch (e) { return e.stack.includes(':1:') && e.line === 1 } })()"));
    js("cellValue = undefined");
}

static void the_frames_of_a_throw_can_be_read_alone(void)
{
    run("test.js", "(function thrower() { throw 5 })()");
    LkValue cell = JSGlobalObject__tryTakeException(ctx);
    Holder *holder = hold();
    JSC__Exception__getStackTrace(cell, ctx, &holder->exception.stack);
    CHECK(holder->exception.stack.frames_length == 2 && frame_is(holder, 0, "thrower", "test.js", 1, 3));
    drop(holder);
    JSC__VM__throwError(rt, ctx, cell);
    holder = zig(TopExceptionScope__pureException(&(JSContext *){ ctx }) == LK_EMPTY ? LK_EMPTY : JSGlobalObject__tryTakeException(ctx));
    CHECK(holder->exception.stack.frames_length == 2);
    drop(holder);
    run("test.js", "(function first() { throw 5 })()");
    JS_FreeValue(ctx, JS_GetException(ctx));
    run("test.js", "(function second() { throw 6 })()");
    holder = zig(JSGlobalObject__tryTakeException(ctx));
    CHECK(frame_is(holder, 0, "second", "test.js", 1, 3));
    drop(holder);
    holder = hold();
    JSC__Exception__getStackTrace(error_pending_cell(ctx), ctx, &holder->exception.stack);
    CHECK(holder->exception.stack.frames_length == 0);
    drop(holder);
}

static void a_throw_that_was_swallowed_is_forgotten(void)
{
    js("globalThis.kept = new (class A extends Error { get name() { throw 1 } })('z')");
    js("Error.prepareStackTrace = () => 'P'");
    IS("kept.stack", "P");
    js("Error.prepareStackTrace = undefined");
    run("test.js", "(function second() { throw 1 })()");
    Holder *holder = zig(JSGlobalObject__tryTakeException(ctx));
    CHECK(frame_is(holder, 0, "second", "test.js", 1, 3));
    drop(holder);
    js("kept = undefined");
}

static void a_throw_in_another_realm_is_forgotten_too(void)
{
    JSContext *other = lk_context_create(rt, (void *)0x1234567890ull);
    lk_error_install(other);
    const char *source = "globalThis.first = function first() { throw 1 }; globalThis.second = function second() { throw 1 }; globalThis";
    give("realm", lk_own(other, JS_Eval(other, source, strlen(source), "other.js", JS_EVAL_TYPE_GLOBAL)));
    run("test.js", "realm.first()");
    JSGlobalObject__tryTakeException(ctx);
    run("test.js", "realm.second()");
    Holder *holder = zig(JSGlobalObject__tryTakeException(ctx));
    CHECK(frame_is(holder, 0, "second", "other.js", 1, 3));
    drop(holder);
    js("realm = undefined");
    lk_context_destroy(other);
}

static void a_stack_can_be_read_through_a_prototype(void)
{
    js("globalThis.inherits = prepare => { const child = Object.create(new Error('p')); Error.prepareStackTrace = prepare(child); return child }");
    IS("(() => { const child = inherits(c => () => { Object.setPrototypeOf(c, null); return 'P' }); const s = child.stack; Error.prepareStackTrace = undefined; return String(s) })()", "undefined");
    IS("(() => { const child = inherits(c => () => { Object.setPrototypeOf(c, null); return 'P' }); child.stack = 'set'; Error.prepareStackTrace = undefined; return child.stack + Object.hasOwn(child, 'stack') })()", "settrue");
    IS("(() => { const child = inherits(() => () => 'P'); const s = child.stack; Error.prepareStackTrace = undefined; return s })()", "P");
    IS("(() => { const child = inherits(() => () => { throw new RangeError('no') }); try { child.stack = { heap: 1 } } catch (e) { return e.name } finally { Error.prepareStackTrace = undefined } })()", "RangeError");
    js("inherits = undefined");
}

static void collects_the_lines_above(void)
{
    run("test.js", "globalThis.kept = (\nfunction lines() {\n  const one = 1\n  const two = 2\n  return new Error('l')\n})()");
    LkValue kept = js("kept");
    Holder *holder = zig(kept);
    ZigException__collectSourceLines(kept, ctx, &holder->exception);
    CHECK(bun_equals(&holder->lines[0], "  return new Error('l')") && holder->numbers[0] == 4);
    CHECK(bun_equals(&holder->lines[1], "  const two = 2") && bun_equals(&holder->lines[2], "  const one = 1") && bun_equals(&holder->lines[3], "function lines() {"));
    CHECK(holder->numbers[3] == 1 && holder->numbers[4] == -1 && frame_is(holder, 0, "lines", "test.js", 5, 3));
    drop(holder);
    js("kept = undefined");
    CHECK(run("test.js", "(function thrower() {\nthrow 5 })()") == LK_EMPTY);
    LkValue cell = JSGlobalObject__tryTakeException(ctx);
    holder = zig(cell);
    ZigException__collectSourceLines(cell, ctx, &holder->exception);
    CHECK(bun_equals(&holder->lines[0], "throw 5 }") && holder->numbers[1] == -1);
    drop(holder);
    holder = hold();
    ZigException__collectSourceLines(LK_EMPTY, ctx, &holder->exception);
    CHECK(holder->numbers[0] == -1);
    drop(holder);
}

static LkValue asks_for_its_caller(JSContext *context, LkCallFrame *frame)
{
    BunString file = { .tag = LK_BUN_STRING_EMPTY };
    unsigned line = 7, column = 7;
    Bun__CallFrame__getCallerSrcLoc(frame, context, &file, &line, &column);
    JSValue text = lk_from_bun(context, &file);
    give("callerFile", lk_own(context, text));
    give("callerLine", LK_NUMBER | line);
    give("callerColumn", LK_NUMBER | column);
    give("callerNumber", LK_NUMBER | JSC__JSGlobalObject__getCallerLineNumber(context));
    error_drop_bun_string(&file);
    CHECK(!strcmp(Bun__CallFrame__describeFrame(frame), "ask with 2 arguments"));
    return LK_UNDEFINED;
}

/// Who runs, by name, with the line for code and a star for a constructor, the innermost first.
static JSValue walked(JSContext *realm, JSValueConst this_value, int argc, JSValueConst *argv)
{
    char text[512];
    size_t length = 0;
    for (JSWalk walk = js_walk_begin(rt); walk.frame; js_walk_next(&walk)) {
        const char *name = get_func_name(realm, walk.function);
        int column;
        length += snprintf(text + length, sizeof(text) - length, "%s%s%s", length ? " " : "", name && *name ? name : "-", walk.is_constructor ? "*" : "");
        if (walk.code)
            length += snprintf(text + length, sizeof(text) - length, ":%d", walk.pc ? find_line_num(realm, walk.code, js_walk_position(&walk), &column) : 0);
        JS_FreeCString(realm, name);
        CHECK(walk.code == JS_GetFunctionBytecode(walk.function) && (!walk.code || !walk.pc || (js_walk_position(&walk) >= 0 && js_walk_position(&walk) < walk.code->byte_code_len)));
    }
    return JS_NewStringLen(realm, text, length);
}

static void the_walk_says_who_runs(void)
{
    static const char source[] =
        "function inner() { return walked(); }\n"
        "function outer() {\n"
        "  return [1].map(function each() {\n"
        "    return inner() + '';\n"
        "  })[0];\n"
        "}\n"
        "class Made { constructor() {\n"
        "  this.seen = outer(); } }\n"
        "class Below extends Made { get own() { return walked(); } }\n"
        "function* gives() { yield walked(); }\n"
        "globalThis.seen = [new Below().seen, new Below().own, [...gives()][0], eval('walked()')];\n";
    const JSWalk nobody = js_walk_begin(rt);
    CHECK(!nobody.frame && !nobody.code && JS_IsUndefined(nobody.function));
    JSValue function = JS_NewCFunction(ctx, walked, "walked", 0);
    give("walked", lk_own(ctx, function));
    JSValue done = JS_Eval(ctx, source, sizeof(source) - 1, "walk.js", JS_EVAL_TYPE_GLOBAL);
    CHECK(!JS_IsException(done));
    JS_FreeValue(ctx, done);
    IS("seen[0]", "walked inner:1 each:4 map outer:3 Made*:8 Below*:9 <eval>:11");
    IS("seen[1]", "walked get own:9 <eval>:11");
    CHECK(holds("seen[2].startsWith('walked gives:10 ') && seen[2].endsWith(' <eval>:11')"));
    IS("seen[3]", "walked <eval>:1 <eval>:11");
    js("delete globalThis.walked; delete globalThis.seen");
}

static void finds_the_caller_of_a_host_function(void)
{
    give_function("ask", asks_for_its_caller);
    js("\n[1].map(() => ask(1, 2))");
    IS("[callerFile, callerLine, callerColumn > 0, callerNumber].join()", "test.js,2,true,2");
    run("node:fs", "globalThis.through = f => f(1, 2)");
    js("\n\nthrough(ask)");
    IS("[callerFile, callerNumber].join()", "node:fs,3");
    run("/mapped.js", "ask(1, 2)");
    IS("[callerFile, callerLine, callerNumber].join()", "/src/original.ts,101,101");
    BunString file = { .tag = LK_BUN_STRING_EMPTY };
    unsigned line = 7, column = 7;
    JSC__JSGlobalObject__getCallerSrcLoc(ctx, &file, &line, &column);
    CHECK(file.tag == LK_BUN_STRING_EMPTY && !line && !column && !JSC__JSGlobalObject__getCallerLineNumber(ctx));
    js("ask = through = undefined");
}

static LkValue captures_a_call_site(JSContext *context, LkCallFrame *frame)
{
    return ExpectDeferred__captureCallSite(context);
}

static LkValue continues_a_stack(JSContext *context, LkCallFrame *frame)
{
    ExpectDeferred__continueStackAt(context, frame->argv[0], frame->argv[1]);
    return LK_UNDEFINED;
}

static bool is_located(const char *call_site, const char *file, unsigned at_line)
{
    BunString url = { .tag = LK_BUN_STRING_EMPTY };
    unsigned line = 0, column = 0;
    ExpectDeferred__location(ctx, js(call_site), &url, &line, &column);
    bool is_right = bun_equals(&url, file) && line == at_line && (column > 0) == (at_line > 0);
    error_drop_bun_string(&url);
    return is_right;
}

static void a_deferred_matcher_fails_where_it_was_called(void)
{
    give_function("toBe", captures_a_call_site);
    give_function("continueStack", continues_a_stack);
    js("globalThis.fails = function fails() { return new Error('late') }");
    run("/a.test.js", "\nfunction inTest() { return toBe() }\nglobalThis.site = inTest()");
    CHECK(is_located("site", "/a.test.js", 2));
    CHECK(error_exception_of(js("site")) && holds("typeof site === 'object'"));
    collect();
    js("globalThis.late = (function matcher() { return fails() })(); continueStack(late, site)");
    IS("[head(late), late.line, late.sourceURL].join()", "Error: late,1,test.js");
    IS("late.stack.split('\\n').slice(1).map(l => l.trim().replace(/:\\d+/g, '')).join()",
        "at fails (test.js),at matcher (test.js),at test.js,at toBe (unknown),at inTest (/a.test.js),at /a.test.js");
    js("late = fails(); globalThis.read = late.stack; continueStack(late, site)");
    CHECK(holds("late.stack === read"));
    LkValue made_by_rust = lk_own(ctx, JS_NewError(ctx));
    CHECK(error_trace_of(ctx->rt, WriteBarrier_get(&error_object(lk_decode(made_by_rust))->u.object_data))->count == 0);
    ExpectDeferred__continueStackAt(ctx, made_by_rust, js("site"));
    give("late", made_by_rust);
    IS("[at(late.stack), late.line, late.sourceURL].join()", "at toBe (unknown),2,/a.test.js");
    js("late = fails(); Error.stackTraceLimit = 2; continueStack(late, site); Error.stackTraceLimit = 10");
    IS("String(late.stack.split('\\n').length)", "3");
    js("continueStack(1, site); continueStack(fails(), 1); continueStack(fails(), undefined); continueStack({}, site)");
    CHECK(!JS_HasException(ctx));
    run("node:events", "globalThis.through = f => f()");
    run("/mapped.js", "globalThis.site = through(toBe)");
    CHECK(is_located("site", "/src/original.ts", 101));
    CHECK(is_located("undefined", "", 0) && is_located("new Error", "", 0));
    give("site", ExpectDeferred__captureCallSite(ctx));
    CHECK(is_located("site", "", 0));
    js("site = late = read = through = fails = toBe = continueStack = undefined");
}

static void a_deferred_matcher_keeps_who_awaits_it(void)
{
    give_function("toBe", captures_a_call_site);
    give_function("continueStack", continues_a_stack);
    js("async function testBody() { await null; globalThis.site = toBe(); }; async function runs() { await testBody() }; runs()");
    jobs();
    js("async function innerMatcher() { await null; globalThis.late = new Error('late') }; async function outerMatcher() { await innerMatcher() }; outerMatcher()");
    jobs();
    js("continueStack(late, site)");
    IS("late.stack.split('\\n').slice(1).map(l => l.trim().replace(/:\\d+/g, '')).join()",
        "at innerMatcher (test.js),at toBe (unknown),at testBody (test.js),at async runs (test.js)");
    js("site = late = toBe = continueStack = undefined");
}

static void reads_the_text_of_functions(void)
{
    BunString text = { .tag = LK_BUN_STRING_EMPTY };
    bool flag = false;
    CHECK(JSC__JSFunction__getSourceCode(js("(function f(a, \u00e9) { return a })"), &text));
    CHECK(text.impl.wtf->length == 29);
    error_drop_bun_string(&text);
    CHECK(!JSC__JSFunction__getSourceCode(js("Map"), &text) && !JSC__JSFunction__getSourceCode(js("5"), &text));
    CHECK(takes(Bun__JSFunction__compiledSource(js("(a => a)"), &flag), "a => a") && !flag);
    CHECK(takes(Bun__JSFunction__compiledSource(js("({ class (a) {} }).class"), &flag), "class (a) {}"));
    CHECK(Bun__JSFunction__compiledSource(js("(class A {})"), &flag).tag == LK_BUN_STRING_DEAD && !flag);
    CHECK(Bun__JSFunction__compiledSource(js("Map"), &flag).tag == LK_BUN_STRING_DEAD && !flag);
    CHECK(Bun__JSFunction__sourceFromParameters(js("(a => a)"), &flag).tag == LK_BUN_STRING_DEAD);
    LkValue stripped = js("(function stripped() {})");
    JSFunctionBytecode *code = JS_GetFunctionBytecode(lk_decode(stripped));
    js_free_source_text(rt, code->text);
    code->text = NULL;
    code->source = NULL;
    CHECK(Bun__JSFunction__compiledSource(stripped, &flag).tag == LK_BUN_STRING_DEAD && flag);
}

static void applies_the_option_of_the_command_line(void)
{
    exec_argv = LK_UNDEFINED;
    Bun__applyStackTraceLimitOption(ctx);
    IS("Error.stackTraceLimit", "10");
    exec_argv = js("['--stack-trace-limit=3', '--trace-event-categories', '--stack-trace-limit=9', '--stack-trace-limit', '25']");
    Bun__applyStackTraceLimitOption(ctx);
    IS("Error.stackTraceLimit", "25");
    exec_argv = js("['--stack-trace-limit=x']");
    Bun__applyStackTraceLimitOption(ctx);
    IS("Error.stackTraceLimit", "25");
    int before = reports;
    exec_argv = js("[{ toString() { throw new RangeError('word') } }]");
    Bun__applyStackTraceLimitOption(ctx);
    CHECK(reports == before + 1);
    IS("reported.message", "word");
    js("Error.stackTraceLimit = 10");
}

static void makes_a_stand_in(void)
{
    give("made", Bun__createStandInForRemovedInstance(ctx, js("(globalThis.Gone = class Gone {})")));
    CHECK(holds("made instanceof Gone"));
    CHECK(Bun__createStandInForRemovedInstance(ctx, js("({ get prototype() { throw new RangeError('p') } })")) == LK_EMPTY);
    CHECK(threw("RangeError"));
}

static int stop_questions, stop_question;

static int is_stop_question(JSContext *c, void *opaque)
{
    return ++stop_questions == stop_question;
}

/// The function that is stopped still goes over its memory when the error of the stop is made. A function that prepares the stack could take the
/// memory away, so none may run then, neither from the engine nor from here.
static void a_stop_runs_no_function_of_the_script(void)
{
    js("globalThis.prepared_for_a_stop = 0; globalThis.numbers = new Float64Array(1 << 16).map((_, i) => i * 7919 % 65537);"
       "Error.prepareStackTrace = () => { prepared_for_a_stop++; numbers.buffer.transfer(16) }");
    int stops = 0;
    for (stop_question = 1; stop_question < 100; stop_question += 7) {
        stop_questions = 0;
        JS_SetInterruptHandler(rt, is_stop_question, NULL);
        JSValue result = JS_Eval(ctx, "numbers.toSorted()", 18, "sort.js", JS_EVAL_TYPE_GLOBAL);
        JS_SetInterruptHandler(rt, NULL, NULL);
        JSValue error = JS_GetException(ctx);
        stops += JS_IsException(result) && JS_IsUncatchableError(error);
        JS_FreeValue(ctx, error);
        JS_FreeValue(ctx, result);
    }
    CHECK(stops > 5);
    IS("prepared_for_a_stop", "0");
    js("Error.prepareStackTrace = undefined; delete globalThis.numbers; delete globalThis.prepared_for_a_stop");
}

static void errors_hold_nothing_back(void)
{
    js("globalThis.weak = (() => { let target = {}; const e = new Error('x'); e.self = e; e.target = target; try { throw e } catch {} return new WeakRef(target) })()");
    collect();
    CHECK(holds("weak.deref() === undefined"));
    js("globalThis.weak = (() => { let f = () => new Error('x'); globalThis.kept = f(); kept.stack; return new WeakRef(f) })()");
    collect();
    CHECK(holds("weak.deref() === undefined"));
    js("for (const k of Object.keys(globalThis)) globalThis[k] = undefined");
}

static void throws_for_an_argument_of_the_wrong_type(void)
{
    Bun__throwInvalidArgType(ctx, js("5"), "callback", "function");
    give("thrown", lk_own(ctx, JS_GetException(ctx)));
    IS("[thrown.name, thrown.code, thrown.message].join('|')",
        "TypeError|ERR_INVALID_ARG_TYPE|The \"callback\" argument must be of type function. Received type number (5)");
    Bun__throwInvalidArgType(ctx, js("null"), "options", "object");
    give("thrown", lk_own(ctx, JS_GetException(ctx)));
    IS("thrown.message", "The \"options\" argument must be of type object. Received null");
}

static void gives_an_error_a_stack_without_frames(void)
{
    js("globalThis.proto = Object.create(Error.prototype); proto.name = 'NativeError'; globalThis.seen = []");
    js("Error.prepareStackTrace = (error, sites) => { seen.push(sites.length); return 'made at the read' }");
    LkValue prototype = js("proto");
    LkValue error;
    {
        JSValue made = JS_NewObjectProtoClass(ctx, lk_decode(prototype), JS_CLASS_ERROR);
        lk_error_give_empty_stack(ctx, made);
        error = lk_own(ctx, made);
    }
    give("error", error);
    CHECK(holds("seen.length === 0 && !('line' in error) && !('column' in error)"));
    CHECK(holds("error.stack === 'made at the read' && seen.join() === '0'"));
    js("delete Error.prepareStackTrace; error = proto = seen = undefined");
}

static void an_error_born_without_frames_gets_the_position_of_a_capture(void)
{
    static const char *const touches[] = { "0", "delete born.line", "born.added = 1" };
    for (size_t i = 0; i < countof(touches); i++) {
        give("born", lk_own(ctx, JS_NewError(ctx)));
        js(touches[i]);
        js("(function h() { Error.captureStackTrace(born) })()");
        CHECK(holds("born.line === 1 && born.column > 0 && born.sourceURL === 'test.js' && born.stack.includes('at h')"));
    }
    JSValue made = JS_NewError(ctx);
    lk_error_give_empty_stack(ctx, made);
    give("born", lk_own(ctx, made));
    js("(function h() { Error.captureStackTrace(born) })()");
    CHECK(holds("!('line' in born) && !('column' in born) && !('sourceURL' in born) && born.stack.includes('at h')"));
    js("born = undefined");
}

static void a_capture_gives_an_error_born_without_frames_its_position_over_what_the_program_put(void)
{
    give("born", lk_own(ctx, JS_NewError(ctx)));
    js("born.line = 'mine'; born.column = 'mine'; born.sourceURL = 'mine'; (function h() { Error.captureStackTrace(born) })()");
    CHECK(holds("born.line === 1 && born.column > 0 && born.sourceURL === 'test.js'"));
    js("born = undefined");
}

static void check_name(const char *source, const char *header, const char *name)
{
    size_t mark = lk_scope_open(runtime);
    int before = failures;
    js("globalThis.ran = 0");
    LkValue error = js(source);
    give("e", error);
    if (name) {
        Holder *holder = zig(error);
        CHECK(bun_equals(&holder->exception.name, name));
        drop(holder);
        error = js(source);
        give("e", error);
    }
    if (header) {
        IS("e.stack.split('\\n    at ')[0]", header);
    } else {
        CHECK(js("e.stack") == LK_EMPTY);
        CHECK(threw("TypeError"));
    }
    CHECK(holds("ran === 0"));
    if (failures != before)
        printf("     in: %s\n", source);
    js("e = undefined");
    lk_scope_close(runtime, mark);
}

static void an_error_is_named_as_in_bun(void)
{
    const struct { const char *source, *header, *name; } errors[] = {
        { "new Error('m')", "Error: m", "Error" },
        { "new TypeError('m')", "TypeError: m", "TypeError" },
        { "new AggregateError([], 'm')", "AggregateError: m", "AggregateError" },
        { "Object.assign(new Error('m'), { name: 'Custom' })", "Custom: m", "Custom" },
        { "Object.defineProperty(new Error('m'), 'name', { value: 'Hidden' })", "Hidden: m", "Hidden" },
        { "Object.assign(new Error('m'), { name: '' })", "m", "" },
        { "Object.assign(new TypeError('m'), { name: undefined })", "Error: m", "Error" },
        { "Object.assign(new Error('m'), { name: null })", "null: m", "null" },
        { "Object.assign(new Error('m'), { name: -0 })", "0: m", "0" },
        { "Object.assign(new Error('m'), { name: 1e21 })", "1e+21: m", "1e+21" },
        { "Object.assign(new Error('m'), { name: false })", "false: m", "false" },
        { "Object.assign(new Error('m'), { name: 7n })", "7: m", "7" },
        { "Object.assign(new Error('m'), { name: ['wide ', '\u2603'].join('') })", "wide \u2603: m", NULL },
        { "Object.assign(new TypeError('m'), { name: { toString() { ran++; return 'x' } } })", "Error: m", "Error" },
        { "Object.assign(new TypeError('m'), { name: new String('Boxed') })", "Error: m", "Error" },
        { "Object.assign(new TypeError('m'), { name: function named() {} })", "Error: m", "Error" },
        { "Object.defineProperty(new Error('m'), 'name', { get() { ran++; return 'x' } })", "Error: m", "Error" },
        { "Object.defineProperty(new TypeError('m'), 'name', { get() { ran++; throw 1 } })", "TypeError: m", "TypeError" },
        { "Object.defineProperty(Object.setPrototypeOf(new Error('m'), { name: 'Next' }), 'name', { set(v) {} })", "Next: m", "Next" },
        { "new (class X extends Error {})('m')", "Error: m", "Error" },
        { "new (class X extends TypeError {})('m')", "Error: m", "Error" },
        { "(() => { class X extends Error {} X.prototype.name = 'Named'; return new X('m') })()", "Named: m", "Named" },
        { "(() => { class X extends Error {} X.prototype.name = 'Named'; return new (class Y extends X {})('m') })()", "Error: m", "Error" },
        { "new (class X extends Error { name = 'Field' })('m')", "Field: m", "Field" },
        { "new (class X extends Error { get name() { ran++; return 'x' } })('m')", "Error: m", "Error" },
        { "new (class X extends Error { static name = 'Static' })('m')", "Error: m", "Error" },
        { "Object.setPrototypeOf(new Error('m'), { name: 'Swapped' })", "Swapped: m", "Swapped" },
        { "Object.setPrototypeOf(new Error('m'), {})", "Error: m", "Error" },
        { "Object.setPrototypeOf(new TypeError('m'), null)", "Error: m", "Error" },
        { "Object.setPrototypeOf(new Error('m'), RangeError.prototype)", "RangeError: m", "RangeError" },
        { "Object.setPrototypeOf(new Error('m'), Object.create(Object.create({ name: 'Far' })))", "Error: m", "Error" },
        { "Object.setPrototypeOf(new Error('m'), Object.create({ name: 'Low' }, { name: { value: '' } }))", "m", "" },
        { "Object.setPrototypeOf(new Error('m'), Object.create({ name: 'Low' }, { name: { value: undefined } }))", "Error: m", "Error" },
        { "Object.setPrototypeOf(new Error('m'), Object.create({ name: 'Low' }, { name: { value: 5 } }))", "5: m", "5" },
        { "Object.setPrototypeOf(new Error('m'), Object.create(TypeError.prototype, { name: { get() { ran++; return 'x' } } }))", "Error: m", "Error" },
        { "Object.setPrototypeOf(new Error('m'), new Proxy({ name: 'Behind' }, new Proxy({}, { get() { ran++ } })))", "Error: m", "Error" },
        { "Object.setPrototypeOf(new Error('m'), new Proxy(TypeError.prototype, {}))", "Error: m", "Error" },
        { "Object.setPrototypeOf(new Error('m'), DOMException.prototype)", "Error: m", "Error" },
        { "Object.setPrototypeOf(new Error('m'), new DOMException('x', 'AbortError'))", "Error: m", "Error" },
        { "Object.assign(new TypeError('m'), { name: Symbol('s') })", NULL, "" },
        { "Object.setPrototypeOf(new Error('m'), { name: Symbol() })", NULL, "" },
    };
    for (size_t i = 0; i < countof(errors); i++)
        check_name(errors[i].source, errors[i].header, errors[i].name);
    const struct { const char *change, *source, *header, *name, *undo; } changed[] = {
        { "Error.prototype.name = 'Changed'", "new Error('m')", "Changed: m", "Changed", "Error.prototype.name = 'Error'" },
        { "Error.prototype.name = 9", "new Error('m')", "9: m", "9", "Error.prototype.name = 'Error'" },
        { "delete Error.prototype.name", "new Error('m')", "Error: m", "Error", "Object.defineProperty(Error.prototype, 'name', { value: 'Error', writable: true, configurable: true })" },
        { "delete Error.prototype.name; Object.prototype.name = 'Root'", "new Error('m')", "Error: m", "Error", "delete Object.prototype.name; Object.defineProperty(Error.prototype, 'name', { value: 'Error', writable: true, configurable: true })" },
        { "Object.defineProperty(Error.prototype, 'name', { get() { ran++; return 'x' }, configurable: true })", "new Error('m')", "Error: m", "Error", "Object.defineProperty(Error.prototype, 'name', { value: 'Error', writable: true, configurable: true })" },
        { "delete TypeError.prototype.name", "new TypeError('m')", "Error: m", "Error", "Object.defineProperty(TypeError.prototype, 'name', { value: 'TypeError', writable: true, configurable: true })" },
    };
    for (size_t i = 0; i < countof(changed); i++) {
        js(changed[i].change);
        check_name(changed[i].source, changed[i].header, changed[i].name);
        js(changed[i].undo);
    }
    JSContext *other = lk_context_create(rt, (void *)0x1234567890ull);
    lk_error_install(other);
    const char *source = "globalThis";
    give("realm", lk_own(other, JS_Eval(other, source, strlen(source), "other.js", JS_EVAL_TYPE_GLOBAL)));
    check_name("new realm.RangeError('m')", "RangeError: m", "RangeError");
    check_name("new realm.Error('m')", "Error: m", "Error");
    check_name("realm.eval(\"TypeError.prototype.name = 'Abroad'; new TypeError('m')\")", "Abroad: m", "Abroad");
    check_name("realm.eval(\"new (class Y extends RangeError {})('m')\")", "Error: m", "Error");
    js("realm = undefined");
    lk_context_destroy(other);
}

static char told_path[] = "/tmp/lokma-told-XXXXXX";

/// Before the first error of the process, which reads the variable once.
__attribute__((constructor)) static void errors_are_told(void)
{
    int file = mkstemp(told_path);
    if (file >= 0)
        close(file);
    setenv("LOKMA_CUT_TOLD", told_path, 1);
}

/// What was told since the last call. The caller frees it.
static char *told(void)
{
    char *text = NULL;
    size_t size = 0;
    FILE *file = fopen(told_path, "r");
    if (file) {
        if (getdelim(&text, &size, '\0', file) < 0 && text)
            text[0] = '\0';
        fclose(file);
    }
    (void)!truncate(told_path, 0);
    return text ? text : strdup("");
}

static bool tells(const char *first, const char *second)
{
    char *text = told();
    bool found = strstr(text, first) && strstr(text, second) && strchr(text, '\n') == text + strlen(text) - 1;
    if (!found)
        printf("     told: %s\n", text);
    free(text);
    return found;
}

static void an_error_about_a_missing_part_is_told(void)
{
    free(told());
    js("function swallows() { try { throw new TypeError('os was left out of this executable. To keep it\\nbuild') } catch {} }\nfunction outer() { swallows() }");
    js("outer()");
    CHECK(tells("\tos was left out of this executable. To keep it build\t", "\tswallows@"));
    js("outer()");
    CHECK(tells("swallows@", " < outer@"));

    JS_ThrowTypeError(ctx, "%s was left out of this executable", "net");
    JS_FreeValue(ctx, JS_GetException(ctx));
    CHECK(tells("\tnet was left out of this executable\t", "\t"));

    BunString message = { .tag = LK_BUN_STRING_DEAD };
    LkValue made = BunString__toErrorInstance(&message, ctx, 1);
    CHECK(made != LK_EMPTY);
    char *text = told();
    CHECK(!*text);
    free(text);

    js("try { null.x } catch {} try { throw new Error('left out') } catch {} new Error()");
    js("Object.defineProperty(TypeError.prototype, 'message', { get() { throw 1 }, configurable: true }); try { throw new TypeError } catch {}");
    text = told();
    CHECK(!*text);
    free(text);
    js("delete TypeError.prototype.message; TypeError.prototype.message = ''");
    unlink(told_path);
}

/// What the program writes to stderr while `source` runs.
static char *said_by(const char *source, int stream)
{
    int before = dup(STDERR_FILENO), ends[2];
    CHECK(!pipe(ends));
    dup2(stream < 0 ? ends[1] : stream, STDERR_FILENO);
    js(source);
    dup2(before, STDERR_FILENO);
    close(before);
    close(ends[1]);
    char *text = calloc(1, 8192);
    (void)!read(ends[0], text, 8191);
    close(ends[0]);
    return text;
}

static bool says(const char *source, const char *expected)
{
    char *text = said_by(source, -1);
    bool is_same = !strcmp(text, expected);
    if (!is_same)
        printf("     in: %s\n     said: %s\n", source, text);
    free(text);
    return is_same;
}

static void an_error_about_a_missing_part_is_said_once(void)
{
    const char *zlib = "try { throw new TypeError('node:zlib was left out of this executable. To keep it, build with --keep=node:zlib') } catch {}";
    CHECK(says(zlib, ""));
    lk_error_say_missing_parts();
    setenv("NODE_NO_WARNINGS", "1", 1);
    CHECK(says(zlib, "lokma: node:zlib was left out of this executable. To keep it, build with --keep=node:zlib\n"));
    CHECK(says(zlib, ""));
    CHECK(says("try { throw new Error('https://user:secret@host failed: node:zlib was left out of this executable. To keep it, build with --keep=node:zlib') } catch {}", ""));
    CHECK(says("try { throw new Error('secret: node:os was left out of this executable. To keep it, build with --keep=node:os\\nsecret') } catch {}",
        "lokma: node:os was left out of this executable. To keep it, build with --keep=node:os\n"));
    CHECK(says("for (const part of ['a', 'b', 'a']) try { throw new Error(part + ' was left out of this executable. To keep it, build with --no-cut') } catch {}",
        "lokma: a was left out of this executable. To keep it, build with --no-cut\nlokma: b was left out of this executable. To keep it, build with --no-cut\n"));
    CHECK(says("try { throw new Error(\"Bun.s3, Bun.S3Client and s3: URLs was left out of this executable. To keep it, build with --keep=Bun.s3\") } catch {}",
        "lokma: Bun.s3, Bun.S3Client and s3: URLs was left out of this executable. To keep it, build with --keep=Bun.s3\n"));
    CHECK(says("try { throw new Error('my own error') } catch {} try { throw new Error(`Cannot load './x': it isn't in this executable`) } catch {}", ""));

    const char *tls = "globalThis.caught = 0; for (let i = 0; i < 40; i++) try { throw new Error('tls was left out of this executable. To keep it, build with --keep=q:tls') } catch { caught++ }";
    int full[2];
    CHECK(!pipe(full));
    fcntl(full[1], F_SETFL, O_NONBLOCK);
    char room[4096] = { 0 };
    while (write(full[1], room, sizeof(room)) > 0) { }
    fcntl(full[1], F_SETFL, 0);
    free(said_by(tls, full[1]));
    CHECK(holds("caught === 40"));
    close(full[0]);
    close(full[1]);
    CHECK(says(tls, "lokma: tls was left out of this executable. To keep it, build with --keep=q:tls\n"));

    char *files = calloc(1, 1);
    int before_files = dup(STDERR_FILENO), said_files[2];
    CHECK(!pipe(said_files));
    dup2(said_files[1], STDERR_FILENO);
    for (int i = 0; i < 50; i++) {
        char message[64];
        snprintf(message, sizeof(message), "Cannot load '/%d.js': it isn't here", i / 2);
        lk_error_say_refused_file(message);
    }
    dup2(before_files, STDERR_FILENO);
    close(before_files);
    close(said_files[1]);
    files = realloc(files, 4096);
    ssize_t read_files = read(said_files[0], files, 4095);
    files[read_files > 0 ? read_files : 0] = 0;
    close(said_files[0]);
    int lines = 0;
    for (const char *at = files; (at = strchr(at, '\n')); at++)
        lines++;
    CHECK(lines == 20 && !strncmp(files, "lokma: Cannot load '/0.js': it isn't here\nlokma: Cannot load '/1.js'", 68));
    free(files);

    signal(SIGPIPE, SIG_DFL);
    int broken[2];
    CHECK(!pipe(broken));
    close(broken[0]);
    free(said_by("try { throw new Error('dns was left out of this executable. To keep it, build with --keep=node:dns') } catch {}", broken[1]));
    close(broken[1]);
    int before = dup(STDERR_FILENO);
    close(STDERR_FILENO);
    js("globalThis.caught = 0; try { throw new Error('net was left out of this executable. To keep it, build with --keep=node:net') } catch { caught++ }");
    dup2(before, STDERR_FILENO);
    close(before);
    CHECK(holds("caught === 1"));
    js("delete globalThis.caught");
}

RUN_TESTS(
    { "installs", installs },
    { "throws for an argument of the wrong type", throws_for_an_argument_of_the_wrong_type },
    { "errors have the properties of JavaScriptCore", errors_have_the_properties_of_javascriptcore },
    { "the position stands where it is first asked for", the_position_stands_where_it_is_first_asked_for },
    { "a position of the program stays when the stack is made", a_position_of_the_program_stays_when_the_stack_is_made },
    { "a stack is captured again as in the stock Bun", a_stack_is_captured_again_as_in_the_stock_bun },
    { "a capture leaves what refuses the stack as it was", a_capture_leaves_what_refuses_the_stack_as_it_was },
    { "a stack is captured on a frozen object with a preparing function", a_stack_is_captured_on_a_frozen_object_with_a_preparing_function },
    { "a capture gives an error born without frames its position over what the program put", a_capture_gives_an_error_born_without_frames_its_position_over_what_the_program_put },
    { "the header is made when the stack is read", the_header_is_made_when_the_stack_is_read },
    { "the limit is read when an error is made", the_limit_is_read_when_an_error_is_made },
    { "a thrown error keeps the stack it was made with", a_thrown_error_keeps_the_stack_it_was_made_with },
    { "columns count from one on every line", columns_count_from_one_on_every_line },
    { "a call is where its name is", a_call_is_where_its_callee_ends },
    { "every line terminator counts a line", every_line_terminator_counts_a_line },
    { "a file compiled under a script is not text of that script", a_file_compiled_under_a_script_is_not_text_of_that_script },
    { "a file that begins with the pragma of a bundle reports the columns of compiled text", a_file_that_begins_with_the_pragma_of_a_bundle_reports_the_columns_of_compiled_text },
    { "the files of an executable report the columns of compiled text", the_files_of_an_executable_report_the_columns_of_compiled_text },
    { "frames are named as in Node", frames_are_named_as_in_node },
    { "positions are those of the original file", positions_are_those_of_the_original_file },
    { "remaps a place for other units", remaps_a_place_for_other_units },
    { "captures a stack for any object", captures_a_stack_for_any_object },
    { "a tail call of strict code leaves no frame", a_tail_call_of_strict_code_leaves_no_frame },
    { "tail frames can be kept", tail_frames_can_be_kept },
    { "native code that emits leaves no frame", native_code_that_emits_leaves_no_frame },
    { "appends the frames of one error to another", appends_the_frames_of_one_error_to_another },
    { "calls prepareStackTrace when the stack is read", calls_prepare_stack_trace_when_the_stack_is_read },
    { "gives call sites every method of V8", gives_call_sites_every_method_of_v8 },
    { "the default prepareStackTrace formats", the_default_prepare_stack_trace_formats },
    { "a stack shows who awaits", a_stack_shows_who_awaits },
    { "a stack shows who awaits keyed promises", a_stack_shows_who_awaits_keyed_promises },
    { "native errors get the stack of what awaits", native_errors_get_the_stack_of_what_awaits },
    { "scopes see what is pending", scopes_see_what_is_pending },
    { "says whether a call has thrown", says_whether_a_call_has_thrown },
    { "a termination cannot be caught", a_termination_cannot_be_caught },
    { "a termination comes again until it is seen", a_termination_comes_again_until_it_is_seen },
    { "a script ends where it asks to", a_script_ends_where_it_asks_to },
    { "another thread stops a loop", another_thread_stops_a_loop },
    { "another thread ends a wait", another_thread_ends_a_wait },
    { "reports what a callback throws", reports_what_a_callback_throws },
    { "makes errors for Rust", makes_errors_for_rust },
    { "a native error has the stack of its caller", a_native_error_has_the_stack_of_its_caller },
    { "the call stack is that of the callers", the_call_stack_is_that_of_the_callers },
    { "makes system errors", makes_system_errors },
    { "a plain object is captured in its realm", a_plain_object_is_captured_in_its_realm },
    { "a global object gets no stack", a_global_object_gets_no_stack },
    { "a host function can have no name in a stack", a_host_function_can_have_no_name_in_a_stack },
    { "a failed allocation can be caught", a_failed_allocation_can_be_caught },
    { "makes an error from its parts", makes_an_error_from_its_parts },
    { "an object gets the text of JavaScriptCore", an_object_gets_the_text_of_javascriptcore },
    { "every code has its class", every_code_has_its_class },
    { "describes values as Node does", describes_what_is_out_of_range },
    { "describes values as Node does", describes_values_as_node_does },
    { "inspects a value for a message", inspects_a_value_for_a_message },
    { "writes the messages of Node", writes_the_messages_of_node },
    { "makes abort errors", makes_abort_errors },
    { "prints a construction where new is", prints_a_construction_where_new_is },
    { "an error of a class begins where new is", an_error_of_a_class_begins_where_new_is },
    { "describes an error for Rust", describes_an_error_for_rust },
    { "code types and async frames reach Rust", code_types_and_async_frames_reach_rust },
    { "frames are read from the text of a stack", frames_are_read_from_the_text_of_a_stack },
    { "describes what is no error", describes_what_is_no_error },
    { "an uncaught error shows where it was made and thrown", an_uncaught_error_shows_where_it_was_made_and_thrown },
    { "a throw is at the end of its value", a_throw_is_at_the_end_of_its_value },
    { "the frames of a throw can be read alone", the_frames_of_a_throw_can_be_read_alone },
    { "a throw that was swallowed is forgotten", a_throw_that_was_swallowed_is_forgotten },
    { "a throw in another realm is forgotten too", a_throw_in_another_realm_is_forgotten_too },
    { "a stack can be read through a prototype", a_stack_can_be_read_through_a_prototype },
    { "an error is named as in Bun", an_error_is_named_as_in_bun },
    { "collects the lines above", collects_the_lines_above },
    { "the walk says who runs", the_walk_says_who_runs },
    { "finds the caller of a host function", finds_the_caller_of_a_host_function },
    { "a deferred matcher fails where it was called", a_deferred_matcher_fails_where_it_was_called },
    { "a deferred matcher keeps who awaits it", a_deferred_matcher_keeps_who_awaits_it },
    { "gives an error a stack without frames", gives_an_error_a_stack_without_frames },
    { "an error born without frames gets the position of a capture", an_error_born_without_frames_gets_the_position_of_a_capture },
    { "reads the text of functions", reads_the_text_of_functions },
    { "applies the option of the command line", applies_the_option_of_the_command_line },
    { "makes a stand-in", makes_a_stand_in },
    { "a stop runs no function of the script", a_stop_runs_no_function_of_the_script },
    { "an error about a missing part is told", an_error_about_a_missing_part_is_told },
    { "an error about a missing part is said once", an_error_about_a_missing_part_is_said_once },
    { "errors hold nothing back", errors_hold_nothing_back })
