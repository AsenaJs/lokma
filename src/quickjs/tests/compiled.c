#define TEST_MODULE_FROM_BYTECODE
#define TEST_MODULE_MORE_TESTS                                      \
    { "everything runs from bytecode", everything_runs_from_bytecode }, \
    { "keeps the attributes of an import", keeps_the_attributes_of_an_import }, \
    { "keeps names, places and lines", keeps_names_places_and_lines }, \
    { "holds no source text", holds_no_source_text }, \
    { "cuts the text of a function out of its file", cuts_the_text_of_a_function_out_of_its_file }, \
    { "cuts out of wide text", cuts_out_of_wide_text }, \
    { "gives files that import each other their own text", gives_files_that_import_each_other_their_own_text }, \
    { "keeps the text for the compile cache", keeps_the_text_for_the_compile_cache }, \
    { "refuses the bytes of another engine", refuses_the_bytes_of_another_engine }, \
    { "says no to a syntax error", says_no_to_a_syntax_error }, \
    { "reads wide text", reads_wide_text },                         \
    { "reads no attributes from a prototype", reads_no_attributes_from_a_prototype }, \
    { "refuses bytes of the other kind", refuses_bytes_of_the_other_kind }, \
    { "names a CommonJS file as it is loaded", names_a_commonjs_file_as_it_is_loaded }, \
    { "runs the text in place of bytes that do not fit", runs_the_text_in_place_of_bytes_that_do_not_fit }, \
    { "compares the text however it is stored", compares_the_text_however_it_is_stored }, \
    { "keeps the named groups of a pattern", keeps_the_named_groups_of_a_pattern },

static void everything_runs_from_bytecode(void);
static void keeps_the_attributes_of_an_import(void);
static void keeps_names_places_and_lines(void);
static void holds_no_source_text(void);
static void cuts_the_text_of_a_function_out_of_its_file(void);
static void cuts_out_of_wide_text(void);
static void gives_files_that_import_each_other_their_own_text(void);
static void keeps_the_text_for_the_compile_cache(void);
static void refuses_the_bytes_of_another_engine(void);
static void says_no_to_a_syntax_error(void);
static void reads_wide_text(void);
static void reads_no_attributes_from_a_prototype(void);
static void refuses_bytes_of_the_other_kind(void);
static void names_a_commonjs_file_as_it_is_loaded(void);
static void runs_the_text_in_place_of_bytes_that_do_not_fit(void);
static void compares_the_text_however_it_is_stored(void);
static void keeps_the_named_groups_of_a_pattern(void);

#include "module.c"

typedef struct Made {
    uint8_t *bytes;
    size_t length;
    const char *name;
} Made;

static Made make(const char *name, const char *text, bool is_module)
{
    BunString url = bun(name);
    BunString source = owned(text);
    Made made = { .name = name };
    void *handle = NULL;
    bool succeeded = (is_module ? generateCachedModuleByteCodeFromSourceCode : generateCachedCommonJSProgramByteCodeFromSourceCode)(&url, &source, UINT32_MAX, false, &made.bytes, &made.length, &handle, NULL);
    CHECK(succeeded == (made.bytes != NULL) && handle == made.bytes);
    CHECK(!made.bytes || made.length > sizeof(CompiledHeader));
    module_string_free(&source);
    return made;
}

static LkValue run(const Made *made)
{
    JSValue name = JS_NewString(ctx, made->name);
    LkValue result = lk_own(ctx, lk_compiled_script(ctx, made->bytes, made->length, name, NULL));
    JS_FreeValue(ctx, name);
    return result;
}

static void everything_runs_from_bytecode(void)
{
    reset();
    keeps_no_text = true;
    int before = given_as_bytecode;
    file("/compiled/entry.js", ESM, "import { twice } from './twice.js'; import cjs from './common.js'; globalThis.compiledAnswer = [twice(4), cjs.name, import.meta.url]; export {}");
    file("/compiled/twice.js", ESM, "export const twice = x => x * 2; export default class { }");
    file("/compiled/common.js", CJS, "exports.name = __filename; module.exports.required = require('./twice.js').twice(1);");
    load("/compiled/entry.js");
    CHECK(holds("compiledAnswer[0] === 8 && compiledAnswer[1] === '/compiled/common.js'"));
    CHECK(given_as_bytecode == before + 3);
    keeps_no_text = false;
}

static void keeps_the_attributes_of_an_import(void)
{
    reset();
    file("/compiled/data.js", ESM, "import plain from './text.js'; import text from './text.js' with { type: 'text' }; globalThis.compiledTypes = [typeof plain, text]");
    file("/compiled/text.js", ESM, "export default function () {}");
    load("/compiled/data.js");
    CHECK(holds("compiledTypes[0] === 'function' && compiledTypes[1] === 'export default function () {}'"));
}

static void keeps_names_places_and_lines(void)
{
    Made made = make("/app/place.js", "(function outer() {\n  return [new Error('here').stack, outer.name, outer.length];\n})", false);
    give("compiledFunction", run(&made));
    CHECK(holds("(() => { const [stack, name, length] = compiledFunction(); return stack.includes('outer') && stack.includes('/app/place.js:2:') && name === 'outer' && length === 0 })()"));
    free(made.bytes);
}

static void keeps_the_named_groups_of_a_pattern(void)
{
    Made made = make("/app/pattern.js", "/(?<year>\\d{4})-(?<month>\\d\\d)|(?<day>x)/.exec('on 2026-12').groups", false);
    give("compiledGroups", run(&made));
    CHECK(holds("JSON.stringify(compiledGroups) === '{\"year\":\"2026\",\"month\":\"12\"}' && 'day' in compiledGroups && compiledGroups.day === undefined"));
    free(made.bytes);
}

static void holds_no_source_text(void)
{
    Made made = make("/app/text.js", "(function () { return class Kept { method() { return 'a string' } } })", false);
    CHECK(memmem(made.bytes, made.length, "a string", 8) != NULL);
    CHECK(memmem(made.bytes, made.length, "return", 6) == NULL);
    give("compiledFunction", run(&made));
    CHECK(holds("String(compiledFunction()) === 'class Kept { [bytecode] }'"));
    free(made.bytes);
}

static JSValue one_character_for_each_byte(const char *text)
{
    return lk_new_latin1(ctx, (const uint8_t *)text, strlen(text));
}

/// Every function of `list`, a list of functions in the text of the program, prints the same from the bytecode as from the text.
static void prints_like_the_text(const char *list, JSValue text)
{
    Made made = make("/app/places.js", list, false);
    BunString string = lk_to_bun(ctx, text);
    JS_FreeValue(ctx, text);
    JSValue name = JS_NewString(ctx, "/app/places.js");
    give("compiledList", lk_own(ctx, lk_compiled_script(ctx, made.bytes, made.length, name, &string)));
    JS_FreeValue(ctx, name);
    module_string_free(&string);
    free(made.bytes);
    give("sourceList", js(list));
    CHECK(holds("compiledList.length === sourceList.length && compiledList.length > 0"));
    CHECK(holds("compiledList.every((made, i) => String(made) === String(sourceList[i]))"));
    CHECK(holds("!compiledList.some(made => String(made).includes('[bytecode]'))"));
    js("compiledList = sourceList = undefined");
}

static const char every_kind_of_function[] =
    "/* first */ (() => { const key = 'made';\n"
    "  function  plain ( a , b = () => 1 ) { return function inner() { return [b, () => { return a }] } }\n"
    "  class A { constructor ( x ) { this.x = x } /* between */ method ( ) { return 1 } static  still() {} get a() { return 1 } set a(v) {}\n"
    "    async * both() {} [ key ] () {} 'a string' () {} 12() {} field = ( ) => this.x; static #p = function ( ) { }; static p() { return A.#p } static { A.block = ( ) => 'block' } }\n"
    "  class B extends A { } const C = class { }; const D = class Named extends (class { }) { x = 1 };\n"
    "  const of = (o, name) => Object.getOwnPropertyDescriptor(o, name), a = new A(1), made = plain(1)();\n"
    "  const o = { method ( ) { }, get g ( ) { return 1 }, set g ( v ) { }, async later ( ) { }, * many ( ) { }, arrow : async ( x ) => x, short : x=>x*2, named : function  ( ) { } };\n"
    "  return [plain, made[0], made[1], plain(1), A, B, C, D, Object.getPrototypeOf(D), A.prototype.method, A.still, of(A.prototype, 'a').get, of(A.prototype, 'a').set, A.prototype.both, A.prototype.made, A.prototype['a string'], A.prototype[12],\n"
    "    a.field, A.p(), A.block, o.method, of(o, 'g').get, of(o, 'g').set, o.later, o.many, o.arrow, o.short, o.named, async function  later ( ) { }, function * ( ) { }, async function * all ( ) { },\n"
    "    eval('( function  evaluated ( ) { } )'), new Function('a', 'b', 'return a'), (0, eval)('(class  Made { })'), Function('return function  inside ( ) { }')()];\n"
    "})()";

static void cuts_the_text_of_a_function_out_of_its_file(void)
{
    reset();
    prints_like_the_text(every_kind_of_function, JS_NewString(ctx, every_kind_of_function));

    Made made = make("/app/moved.js", "[function f() { return 1 }]", false);
    BunString other = owned("[function f() { return 1 }, 2]");
    JSValue name = JS_NewString(ctx, "/app/moved.js");
    give("compiledList", lk_own(ctx, lk_compiled_script(ctx, made.bytes, made.length, name, &other)));
    CHECK(holds("String(compiledList[0]) === 'function f() { [bytecode] }' && compiledList[0]() === 1"));
    JS_FreeValue(ctx, name);
    module_string_free(&other);
    free(made.bytes);
}

static void cuts_out_of_wide_text(void)
{
    static const char wide[] = "['\xf0\x9f\x98\x80\xe2\x82\xac\xc3\xa9', function first() { return '\xf0\x9f\x98\x80' }, (\xc3\xa9) => '\xe2\x82\xac', class \xc3\xa9t { m() { return () => '\xc3\xa9' } }, function last() { }].slice(1)";
    static const char narrow[] = "['\xc3\xa9', function first() { return '\xc3\xa9' }, (\xc3\xa9) => '\xc3\xa9', function last() { }].slice(1)";
    reset();
    prints_like_the_text(wide, JS_NewString(ctx, wide));
    prints_like_the_text(narrow, JS_NewString(ctx, narrow));

    Made made = make("/app/beside.js", narrow, false);
    JSValue bytes = one_character_for_each_byte(narrow);
    BunString file = lk_to_bun(ctx, bytes);
    JS_FreeValue(ctx, bytes);
    CHECK(lk_compiled_fits(ctx, made.bytes, made.length, &file, true));
    JSValue name = JS_NewString(ctx, "/app/beside.js");
    give("compiledList", lk_own(ctx, lk_compiled_script(ctx, made.bytes, made.length, name, &file)));
    CHECK(holds("String(compiledList[2]) === 'function last() { [bytecode] }' && compiledList[0]() === '\\u00e9'"));
    JS_FreeValue(ctx, name);
    module_string_free(&file);
    free(made.bytes);
}

static void gives_files_that_import_each_other_their_own_text(void)
{
    reset();
    keeps_every_text = true;
    file("/compiled/entry.js", ESM, "import { twice } from './twice.js'; import cjs from './common.js'; export function own ( ) { return 1 } globalThis.compiledTexts = [own, twice, cjs.common, cjs.inner()].map(String);");
    file("/compiled/twice.js", ESM, "/* a longer beginning */ export const twice = x  =>  x * 2;");
    file("/compiled/common.js", CJS, "exports.common = function  ( ) { return 2 }; exports.inner = () => class  { }");
    load("/compiled/entry.js");
    CHECK(holds("JSON.stringify(compiledTexts) === JSON.stringify(['function own ( ) { return 1 }', 'x  =>  x * 2', 'function  ( ) { return 2 }', 'class  { }'])"));
    keeps_every_text = false;
}

static Made make_with_source(const char *name, const char *text, bool is_module)
{
    BunString url = bun(name);
    BunString source = owned(text);
    Made made = { .name = name };
    void *handle = NULL;
    bool succeeded = lk_compiled_with_source(&url, &source, is_module, &made.bytes, &made.length, &handle);
    CHECK(succeeded == (made.bytes != NULL) && handle == made.bytes);
    module_string_free(&source);
    return made;
}

static void keeps_the_text_for_the_compile_cache(void)
{
    Made made = make_with_source("/app/kept.js", "(function () { return class Kept { method() { const o = {}; o.missing() } } })", false);
    give("compiledFunction", run(&made));
    CHECK(holds("String(compiledFunction()) === 'class Kept { method() { const o = {}; o.missing() } }'"));
    CHECK(holds("(() => { try { new (compiledFunction())().method() } catch (e) { return e.message.includes('o.missing') } })()"));
    free(made.bytes);
    CHECK(!make_with_source("/app/wrong.js", "let = = 1", true).bytes);
}

static void refuses_the_bytes_of_another_engine(void)
{
    Made made = make("/app/other.js", "1 + 1", false);
    Bun__destroyBytecodeCacheVM();
    CHECK(run(&made) == js("2"));
    ((CompiledHeader *)made.bytes)->engine ^= 1;
    CHECK(run(&made) == LK_EMPTY && threw("SyntaxError"));
    CHECK(holds("thrown.message === 'This program was compiled for another version of the JavaScript engine'"));
    ((CompiledHeader *)made.bytes)->engine ^= 1;
    made.bytes[made.length - 1] ^= 1;
    CHECK(run(&made) == LK_EMPTY && threw("SyntaxError"));
    CHECK(lk_compiled_module(ctx, made.bytes, made.length, NULL) == NULL && threw("SyntaxError"));
    CHECK(lk_compiled_module(ctx, made.bytes, 7, NULL) == NULL && threw("SyntaxError"));
    free(made.bytes);
}

static void says_no_to_a_syntax_error(void)
{
    CHECK(!make("/app/wrong.js", "let = = 1", true).bytes);
    CHECK(!make("/app/wrong.js", "(function () {", false).bytes);
}

static void reads_wide_text(void)
{
    Made made = make("/app/wide.js", "'caf\xc3\xa9 \xe2\x82\xac \xf0\x9f\x98\x80'", false);
    give("compiledText", run(&made));
    CHECK(holds("compiledText === 'caf\\u00e9 \\u20ac \\u{1f600}'"));
    free(made.bytes);
}

static void reads_no_attributes_from_a_prototype(void)
{
    reset();
    file("/compiled/data.js", ESM, "import text from './text.js' with { type: 'text' }; import plain from './plain.js'; globalThis.compiledTypes = [text, typeof plain]");
    file("/compiled/text.js", ESM, "export default function () {}");
    file("/compiled/plain.js", ESM, "export default function () {}");
    js("Array.prototype[1] = { type: 'text' }");
    load("/compiled/data.js");
    js("delete Array.prototype[1]");
    CHECK(holds("compiledTypes[0] === 'export default function () {}' && compiledTypes[1] === 'function'"));

    reset();
    file("/compiled/other.js", ESM, "import plain from './untyped.js' with { other: 'yes' }; globalThis.compiledOther = typeof plain");
    file("/compiled/untyped.js", ESM, "export default function () {}");
    js("Object.prototype.type = 'text'");
    load("/compiled/other.js");
    js("delete Object.prototype.type");
    CHECK(holds("compiledOther === 'function'"));
}

static int definitions(void)
{
    int count = 0;
    struct list_head *el;
    list_for_each(el, &ctx->loaded_modules)
        count++;
    return count;
}

static void refuses_bytes_of_the_other_kind(void)
{
    reset();
    Made script = make("/app/kind.js", "1 + 1", false);
    Made module = make("/app/kind.js", "export default 1", true);
    int before = definitions();

    ((CompiledHeader *)script.bytes)->kind = COMPILED_MODULE;
    CHECK(lk_compiled_module(ctx, script.bytes, script.length, NULL) == NULL && threw("SyntaxError"));
    CHECK(holds("thrown.message === 'The bytecode of this program is damaged'"));

    ((CompiledHeader *)module.bytes)->kind = COMPILED_SCRIPT;
    CHECK(run(&module) == LK_EMPTY && threw("SyntaxError"));
    CHECK(holds("thrown.message === 'The bytecode of this program is damaged'"));
    CHECK(definitions() == before);

    free(script.bytes);
    free(module.bytes);
}

static void names_a_commonjs_file_as_it_is_loaded(void)
{
    reset();
    keeps_no_text = true;
    file("/app/lib/main.js", CJS, "function nested() { return new Error('here').stack }\nexports.nested = nested();\nexports.top = new Error('here').stack;\nexports.load = () => import('./neighbour.js');");
    file("/app/lib/neighbour.js", ESM, "export const here = 'next to it'");
    require_from("/app/lib/x.js");
    CHECK(holds("(() => { globalThis.main = require('./main.js'); return main.top.includes('/app/lib/main.js:') && main.nested.split('\\n')[0].includes('/app/lib/main.js:') })()"));
    CHECK(holds("!main.top.includes('elsewhere') && !main.nested.includes('elsewhere')"));
    js("keep(main.load())");
    jobs();
    CHECK(holds("error === undefined && ns.here === 'next to it'"));
    keeps_no_text = false;
}

static void make_for_another_engine(ModuleResolvedSource *value)
{
    ((CompiledHeader *)value->bytecode.bytes)->engine ^= 1;
}

static uint8_t *lent_bytecode;

static void lend_bytecode(ModuleResolvedSource *value)
{
    value->bytecode.owned = false;
    lent_bytecode = value->bytecode.bytes;
}

static void load_both(const char *esm, const char *commonjs)
{
    reset();
    file("/app/esm.js", ESM, esm);
    file("/app/common.js", CJS, commonjs);
    load("/app/esm.js");
    require_from("/app/x.js");
}

static void runs_the_text_in_place_of_bytes_that_do_not_fit(void)
{
    const char *esm = "globalThis.ranModule = ['new \xc3\xa9', String(() => 'text')]; export {}";
    const char *commonjs = "exports.ran = ['new \xc3\xa9', String(() => 'text')];";
    const char *both_new = "ranModule[0] === 'new \\u00e9' && require('./common.js').ran[0] === 'new \\u00e9'";
    int before = given_as_bytecode;
    keeps_every_text = true;

    load_both(esm, commonjs);
    CHECK(holds(both_new));
    CHECK(holds("ranModule[1] === \"() => 'text'\" && require('./common.js').ran[1] === ranModule[1]"));

    changes_bytecode = make_for_another_engine;
    load_both(esm, commonjs);
    CHECK(holds("error === undefined"));
    CHECK(holds(both_new));
    changes_bytecode = NULL;

    compiled_from = "globalThis.ranModule = ['old']; export {}";
    reset();
    file("/app/esm.js", ESM, esm);
    load("/app/esm.js");
    CHECK(holds("ranModule[0] === 'new \\u00e9'"));
    compiled_from = "(function (exports) { exports.ran = ['old'] })";
    file("/app/common.js", CJS, commonjs);
    require_from("/app/x.js");
    CHECK(holds("require('./common.js').ran[0] === 'new \\u00e9'"));

    changes_bytecode = lend_bytecode;
    compiled_from = "globalThis.ranModule = ['old']; export {}";
    reset();
    file("/app/esm.js", ESM, esm);
    load("/app/esm.js");
    CHECK(holds("ranModule[0] === 'old'"));
    free(lent_bytecode);
    compiled_from = "(function (exports) { exports.ran = ['old'] })";
    file("/app/common.js", CJS, commonjs);
    require_from("/app/x.js");
    CHECK(holds("require('./common.js').ran[0] === 'old'"));
    free(lent_bytecode);
    changes_bytecode = NULL;
    compiled_from = NULL;
    keeps_every_text = false;
    CHECK(given_as_bytecode == before + 8);

    keeps_no_text = true;
    changes_bytecode = make_for_another_engine;
    reset();
    file("/app/esm.js", ESM, esm);
    load("/app/esm.js");
    CHECK(holds("error.message === 'This program was compiled for another version of the JavaScript engine'"));
    file("/app/common.js", CJS, commonjs);
    require_from("/app/x.js");
    CHECK(holds("(() => { try { require('./common.js') } catch (e) { return e.message.includes('another version') } })()"));
    changes_bytecode = NULL;
    keeps_no_text = false;
}

static bool fits(const Made *made, JSValue text)
{
    BunString string = lk_to_bun(ctx, text);
    JS_FreeValue(ctx, text);
    bool result = lk_compiled_fits(ctx, made->bytes, made->length, &string, true);
    module_string_free(&string);
    return result;
}

static void compares_the_text_however_it_is_stored(void)
{
    static const uint16_t units[] = { '1', ' ', '+', ' ', '1' };
    Made narrow = make("/app/narrow.js", "1 + 1", false);
    CHECK(fits(&narrow, one_character_for_each_byte("1 + 1")));
    CHECK(fits(&narrow, lk_new_utf16(ctx, units, countof(units))));
    CHECK(!fits(&narrow, one_character_for_each_byte("1 + 2")));
    CHECK(!fits(&narrow, one_character_for_each_byte("1 + 1 ")));
    Made shortened = { narrow.bytes, sizeof(CompiledHeader) - 1, narrow.name };
    CHECK(!fits(&shortened, one_character_for_each_byte("1 + 1")));
    ((CompiledHeader *)narrow.bytes)->magic ^= 1;
    CHECK(!fits(&narrow, one_character_for_each_byte("1 + 1")));
    CHECK(lk_compiled_fits(ctx, narrow.bytes, narrow.length, NULL, true));
    free(narrow.bytes);

    Made wide = make("/app/wide.js", "'\xc3\xa9 \xe2\x82\xac'", false);
    CHECK(fits(&wide, JS_NewString(ctx, "'\xc3\xa9 \xe2\x82\xac'")));
    CHECK(fits(&wide, one_character_for_each_byte("'\xc3\xa9 \xe2\x82\xac'")));
    CHECK(!fits(&wide, one_character_for_each_byte("'\xc3\xa8 \xe2\x82\xac'")));
    CHECK(!JS_HasException(ctx));
    free(wide.bytes);
}
