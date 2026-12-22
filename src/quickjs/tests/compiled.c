#define TEST_MODULE_FROM_BYTECODE
#define TEST_MODULE_MORE_TESTS                                      \
    { "everything runs from bytecode", everything_runs_from_bytecode }, \
    { "keeps the attributes of an import", keeps_the_attributes_of_an_import }, \
    { "keeps names, places and lines", keeps_names_places_and_lines }, \
    { "holds no source text", holds_no_source_text }, \
    { "refuses the bytes of another engine", refuses_the_bytes_of_another_engine }, \
    { "says no to a syntax error", says_no_to_a_syntax_error }, \
    { "reads wide text", reads_wide_text },

static void everything_runs_from_bytecode(void);
static void keeps_the_attributes_of_an_import(void);
static void keeps_names_places_and_lines(void);
static void holds_no_source_text(void);
static void refuses_the_bytes_of_another_engine(void);
static void says_no_to_a_syntax_error(void);
static void reads_wide_text(void);

#include "module.c"

typedef struct Made {
    uint8_t *bytes;
    size_t length;
} Made;

static Made make(const char *name, const char *text, bool is_module)
{
    BunString url = bun(name);
    BunString source = owned(text);
    Made made = { 0 };
    void *handle = NULL;
    bool succeeded = (is_module ? generateCachedModuleByteCodeFromSourceCode : generateCachedCommonJSProgramByteCodeFromSourceCode)(&url, &source, UINT32_MAX, false, &made.bytes, &made.length, &handle, NULL);
    CHECK(succeeded == (made.bytes != NULL) && handle == made.bytes);
    module_string_free(&source);
    return made;
}

static LkValue run(const Made *made)
{
    return lk_own(ctx, lk_compiled_script(ctx, made->bytes, made->length));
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

static void holds_no_source_text(void)
{
    Made made = make("/app/text.js", "(function () { return class Kept { method() { return 'a string' } } })", false);
    CHECK(memmem(made.bytes, made.length, "a string", 8) != NULL);
    CHECK(memmem(made.bytes, made.length, "return", 6) == NULL);
    give("compiledFunction", run(&made));
    CHECK(holds("String(compiledFunction()) === 'class Kept { [bytecode] }'"));
    free(made.bytes);
}

static void refuses_the_bytes_of_another_engine(void)
{
    Made made = make("/app/other.js", "1 + 1", false);
    CHECK(run(&made) == js("2"));
    ((CompiledHeader *)made.bytes)->engine ^= 1;
    CHECK(run(&made) == LK_EMPTY && threw("SyntaxError"));
    CHECK(holds("thrown.message === 'This program was compiled for another version of the JavaScript engine'"));
    ((CompiledHeader *)made.bytes)->engine ^= 1;
    made.bytes[made.length - 1] ^= 1;
    CHECK(run(&made) == LK_EMPTY && threw("SyntaxError"));
    CHECK(lk_compiled_module(ctx, made.bytes, made.length) == NULL && threw("SyntaxError"));
    CHECK(lk_compiled_module(ctx, made.bytes, 7) == NULL && threw("SyntaxError"));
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
