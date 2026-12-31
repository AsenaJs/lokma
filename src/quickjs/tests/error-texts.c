#include "harness.h"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static const char *conversion(const char *text, char *out)
{
    for (; (text = strchr(text, '%')); text += 2) {
        if (text[1] == '%')
            continue;
        size_t length = strcspn(text, "diouxXeEfgGcsp") + 1;
        memcpy(out, text, length);
        out[length] = '\0';
        return text + length;
    }
    *out = '\0';
    return NULL;
}

static bool takes_the_same_arguments(const char *from, const char *to)
{
    char expected[64], found[64];

    while ((to = conversion(to, found))) {
        from = conversion(from, expected);
        if (!from || strcmp(expected, found))
            return false;
    }
    return true;
}

static char *text_of_engine(const char *name)
{
    char path[4096];
    snprintf(path, sizeof(path), "%.*s../engine/%s", (int)(strrchr(__FILE__, '/') + 1 - __FILE__), __FILE__, name);
    FILE *file = fopen(path, "rb");
    if (!file)
        return NULL;
    long size = fseek(file, 0, SEEK_END) ? -1 : ftell(file);
    rewind(file);
    char *source = size < 0 ? NULL : malloc((size_t)size + 1);
    if (source && fread(source, 1, size, file) != (size_t)size) {
        free(source);
        source = NULL;
    }
    if (source)
        source[size] = '\0';
    fclose(file);
    return source;
}

/// `quickjs.c` with the pieces that it includes behind it.
static char *engine_source(void)
{
    char *source = text_of_engine("quickjs.c");
    if (!source)
        return NULL;
    char name[128];
    int count = 0;
    size_t length = strlen(source), offset = 0;

    while (sscanf(source + offset, "#include \"%127[^\"]\"", name) == 1) {
        const char *end = strchr(source + offset, '\n');
        if (!end) {
            free(source);
            return NULL;
        }
        offset = end - source + 1;
        char *piece = text_of_engine(name);
        size_t bytes = piece ? strlen(piece) : 0;
        char *next = piece && bytes < SIZE_MAX - length ? realloc(source, length + bytes + 1) : NULL;
        if (!next) {
            free(source);
            free(piece);
            return NULL;
        }
        source = next;
        memcpy(source + length, piece, bytes + 1);
        length += bytes;
        free(piece);
        count++;
    }
    CHECK(count > 50);
    return source;
}

static void the_table_is_in_order(void)
{
    for (size_t i = 0; i < countof(js_error_texts); i++) {
        CHECK(!i || strcmp(js_error_texts[i - 1].from, js_error_texts[i].from) < 0);
        CHECK(js_error_text(js_error_texts[i].from) == js_error_texts[i].to);
        CHECK(takes_the_same_arguments(js_error_texts[i].from, js_error_texts[i].to));
    }
    const char *other = "no text of the engine";
    CHECK(js_error_text(other) == other);
    CHECK(js_error_text("")[0] == '\0');
}

/// A text that quickjs-ng has reworded would go out in its words. This finds it after an update.
static void the_engine_says_every_text_of_the_table(void)
{
    char *source = engine_source();
    char quoted[512];

    CHECK(source);
    if (!source)
        return;
    for (size_t i = 0; i < countof(js_error_texts); i++) {
        snprintf(quoted, sizeof(quoted), "\"%s\"", js_error_texts[i].from);
        bool is_said = strstr(source, quoted);
        if (!is_said)
            printf("the engine does not say %s\n", quoted);
        CHECK(is_said);
    }
    free(source);
}

static void errors_have_the_words_of_bun(void)
{
    js("globalThis.message = (f) => { try { f() } catch (e) { return `${e.name}: ${e.message}` } }");
    js("globalThis.syntax = (text) => message(() => (0, eval)(text))");
    CHECK(holds("message(() => 1n / 0n) === 'RangeError: 0 is an invalid divisor value.'"));
    CHECK(holds("message(() => JSON.stringify(1n)) === 'TypeError: JSON.stringify cannot serialize BigInt.'"));
    CHECK(holds("message(() => decodeURI('%')) === 'URIError: URI error'"));
    CHECK(holds("message(() => 'a'.normalize('x')) === 'RangeError: argument does not match any normalization form'"));
    CHECK(holds("message(() => class extends 1 {}) === 'TypeError: The superclass is not a constructor.'"));
    CHECK(holds("message(() => new class { constructor(o) { return o } }) === undefined"));
    CHECK(holds("message(() => { class A { constructor(o) { return o } } class B extends A { #x = 1 } const o = {}; new B(o); new B(o) }) === 'TypeError: Cannot redefine existing private field'"));
    CHECK(holds("message(() => Atomics.load(new Int32Array(1), 1)) === 'RangeError: Access index out of bounds for atomic access.'"));
    CHECK(holds("syntax('let let = 1') === `SyntaxError: Unexpected keyword 'let'. Cannot use 'let' as an identifier name for a LexicalDeclaration.`"));
    CHECK(holds("syntax('switch (1) { default: default: }') === `SyntaxError: Unexpected keyword 'default'. Expected '}' to end a body of a 'switch'.`"));
    CHECK(holds("syntax('async () => { for await (a in b); }') === `SyntaxError: Unexpected keyword 'in'. Expected 'of' in for-await syntax.`"));
    CHECK(holds("syntax('break') === \"SyntaxError: 'break' is only valid inside a switch or loop statement.\""));
    CHECK(holds("syntax('a.#b') === 'SyntaxError: Cannot reference undeclared private names: \"#b\"'"));
    CHECK(holds("message(() => [1].with(5, 1)) === 'RangeError: Array index out of range'"));
}

RUN_TESTS({ "the table is in order", the_table_is_in_order },
    { "the engine says every text of the table", the_engine_says_every_text_of_the_table },
    { "errors have the words of Bun", errors_have_the_words_of_bun })
