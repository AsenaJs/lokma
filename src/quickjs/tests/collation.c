#include "harness.h"
#include "../glue/collation.c"

LkValue Lokma__throwForPart(JSContext *ctx, const char *part, const char *keep)
{
    (void)JS_ThrowTypeError(ctx, "%s %s", part, keep);
    return LK_EMPTY;
}

size_t Bun__intlLeftOut(uint8_t *out, size_t capacity)
{
    return 0;
}

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static int32_t order_of(int difference, size_t a_length, size_t b_length)
{
    if (difference)
        return difference < 0 ? -1 : 1;
    return a_length < b_length ? -1 : a_length > b_length;
}

static void note(uint32_t settings, int width)
{
    give("settings", lk_own(ctx, JS_NewUint32(ctx, settings)));
    give("width", lk_own(ctx, JS_NewInt32(ctx, width)));
}

int32_t Bun__collatorCompareUTF8(uint32_t settings, const uint8_t *a, size_t a_length, const uint8_t *b, size_t b_length)
{
    note(settings, 8);
    return order_of(memcmp(a, b, a_length < b_length ? a_length : b_length), a_length, b_length);
}

int32_t Bun__collatorCompareUTF16(uint32_t settings, const uint16_t *a, size_t a_length, const uint16_t *b, size_t b_length)
{
    note(settings, 16);
    for (size_t i = 0; i < a_length && i < b_length; i++)
        if (a[i] != b[i])
            return order_of(a[i] - b[i], 0, 0);
    return order_of(0, a_length, b_length);
}

/// Says what it was asked in `asked`. Without a tag the locale is the one of the root collation, `xx` cannot be opened, and
/// every other one has the number 5, and what a keyword of its name says.
bool Bun__intlResolveCollator(const CollationRequest *request, CollationResolved *out)
{
    char line[512];
    size_t length = 0;
    for (size_t i = 0; i < request->length && length < 400; i++)
        line[length++] = request->tags[i] ? request->tags[i] : ',';
    snprintf(line + length, sizeof(line) - length, "|%s|%d|%d|%d", request->collation, request->is_search, request->is_numeric, request->case_first);
    give("asked", lk_own(ctx, JS_NewString(ctx, line)));
    if (!strncmp(line, "xx,", 3))
        return false;
    *out = (CollationResolved){
        .locale = request->length ? 5 : COLLATION_IS_ROOT,
        .is_numeric = request->is_numeric < 0 ? strstr(line, "-kn") != NULL : request->is_numeric,
        .case_first = request->case_first < 0 ? 0 : request->case_first,
        .ignores_punctuation = !strncmp(line, "th,", 3),
    };
    return true;
}

static void define_helpers(void)
{
    CHECK(holds("globalThis.used = (locales, options) => { 'a'.localeCompare('b', locales, options); return settings; }; true"));
    CHECK(holds("globalThis.failure = f => { try { f(); } catch (e) { return `${e.name}: ${e.message}`; } return 'nothing'; }; true"));
}

static void replaces_the_function(void)
{
    CHECK(collation_install(ctx));
    CHECK(!collation_install(ctx));
    define_helpers();
    CHECK(holds("String.prototype.localeCompare.name === 'localeCompare' && String.prototype.localeCompare.length === 1"));
    CHECK(holds("var d = Object.getOwnPropertyDescriptor(String.prototype, 'localeCompare'); d.writable && d.configurable && !d.enumerable"));
    CHECK(holds("'a'.localeCompare('b') === -1 && 'b'.localeCompare('a') === 1 && 'a'.localeCompare('a') === 0"));
    CHECK(holds("''.localeCompare() === -1 && 'undefined'.localeCompare() === 0"));
    CHECK(holds("String.prototype.localeCompare.call(12, '12') === 0"));
}

static void passes_the_text_in_its_encoding(void)
{
    CHECK(holds("'ab'.localeCompare('ac') === -1 && width === 8 && settings === 0"));
    CHECK(holds("'a\\u00e9'.localeCompare('a\\u00e9') === 0 && width === 16"));
    CHECK(holds("'a'.localeCompare('a\\u00e9') === -1 && width === 16"));
    CHECK(holds("'\\u017c'.localeCompare('z') === 1 && width === 16"));
    CHECK(holds("'z'.localeCompare('\\u{1f600}') === -1 && width === 16"));
    CHECK(holds("'\\ud800'.localeCompare('\\ud800') === 0"));
    CHECK(holds("var long = 'a'.repeat(10000); (long + 'b').localeCompare(long + 'c') === -1 && width === 8"));
    CHECK(holds("var wide = '\\u0105'.repeat(10000); (wide + wide).localeCompare(wide + wide) === 0 && width === 16"));
}

static void turns_options_into_settings(void)
{
    CHECK(holds("used() === 0 && used(undefined, {}) === 0 && used('en-US') === 0 && used([], 5) === 0"));
    CHECK(holds("used('de') === 5 << 9 && used('de', { sensitivity: 'base' }) === (5 << 9 | 1) && width === 8"));
    CHECK(holds("'\\u00e9'.localeCompare('a', 'tr') === 1 && width === 16 && settings === 5 << 9"));
    CHECK(holds("used(undefined, { sensitivity: 'accent' }) === 2"));
    CHECK(holds("used(undefined, { sensitivity: 'case' }) === 5"));
    CHECK(holds("used(undefined, { sensitivity: 'variant' }) === 0"));
    CHECK(holds("used(undefined, { numeric: true }) === 8 && used(undefined, { numeric: 'false' }) === 8 && used(undefined, { numeric: 0 }) === 0"));
    CHECK(holds("used(undefined, { caseFirst: 'upper' }) === 0x10 && used(undefined, { caseFirst: 'lower' }) === 0x20 && used(undefined, { caseFirst: 'false' }) === 0"));
    CHECK(holds("used(undefined, { ignorePunctuation: true }) === 0x40"));
    CHECK(holds("used(undefined, { usage: 'search' }) === 0x100 && used(undefined, { usage: 'sort' }) === 0"));
    CHECK(holds("used(undefined, { usage: 'search', sensitivity: 'base', numeric: true }) === 0x109"));
    CHECK(holds("used(undefined, { localeMatcher: 'lookup' }) === 0 && used(undefined, { collation: 'default' }) === 0"));
}

static void asks_for_the_locale(void)
{
    CHECK(holds("globalThis.asks = (locales, options) => { globalThis.asked = 'nothing'; used(locales, options); return asked; }; true"));
    CHECK(holds("asks() === 'nothing' && asks('en-US') === 'nothing' && asks(['EN-us', 'de']) === 'nothing' && asks(undefined, { numeric: true, usage: 'search' }) === 'nothing'"));
    CHECK(holds("asks('DE-ch-U-KN') === 'de-ch-u-kn,||0|-1|-1' && asks(['de', 'en-US', 'fr']) === 'de,en-us,fr,||0|-1|-1'"));
    CHECK(holds("asks('de', { collation: 'phonebk', numeric: false, caseFirst: 'upper' }) === 'de,|phonebk|0|0|2' && asks(undefined, { collation: 'eor', caseFirst: 'lower' }) === '|eor|0|-1|1'"));
    CHECK(holds("asks('de', { usage: 'search', numeric: 1, caseFirst: 'false' }) === 'de,||1|1|0' && asks('de', { collation: 'a'.repeat(8) + '-' + 'b'.repeat(8) + '-' + 'c'.repeat(8) }) === 'de,||0|-1|-1'"));
    CHECK(holds("used('de-u-kn') === (5 << 9 | 8) && used('de-u-kn', { numeric: false }) === 5 << 9 && used('de', { caseFirst: 'upper' }) === (5 << 9 | 0x10)"));
    CHECK(holds("used('th') === (5 << 9 | 0x40) && used('th', { ignorePunctuation: false }) === 5 << 9 && used(undefined, { collation: 'eor', numeric: true }) === 8"));
    CHECK(holds("failure(() => used('xx')) === 'TypeError: failed to open the collator of this locale'"));
    CHECK(holds("asks({ length: 1, 0: 'de' }) === 'de,||0|-1|-1' && asks({ length: 3, 2: 'de' }) === 'de,||0|-1|-1' && used({ length: 0, 0: 'x' }) === 0"));
    CHECK(holds("used(5) === 0 && used(true) === 0 && used({}) === 0 && asks([{ toString: () => 'de' }]) === 'de,||0|-1|-1'"));
}

static void takes_the_tags_that_bun_takes(void)
{
    CHECK(holds("['en', 'abcde', 'en-123', 'en-1abc', 'en-u-ab', 'en-u-1a', 'en-t-a1-abc', 'en-t-ja-a1-abc', 'en-t-ja-Latn-JP-macos-a1-abc',"
                " 'en-a-ab', 'en-0-ab', 'en-x-a', 'en-US-x-a-b', 'EN-LATN-us-1901', 'art-lojban', 'cel-gaulish', 'ja-Latn-hepburn-heploc',"
                " 'und-Latn', 'zh-Hant-TW', 'en-t-en-t0-abc', 'en-u-ca-abc-def-kn', 'en-u-kn-ca'].every(t => failure(() => used(t)) === 'nothing')"));
    CHECK(holds("['x', '', 'a-b-c', 'en_US', 'en-u', 'en--US', 'e', 'abcd', 'en-abcd-abcd', 'en-12', 'en-abc', 'zh-cmn-Hans', 'en-u-a1-abc',"
                " 'en-t', 'en-t-a1', 'en-t-ja-macos-macos', 'en-a-a', 'en-x', 'en-x-abcdefghi', 'en-u-kn-abcdefghi', 'en-US-', '-en',"
                " 'en-a-ab-b-cd-a-ef', 'en-fonipa-FONIPA', 'en-u-kn-u-kf', 'zh-min-nan', 'sgn-BE-FR', 'no-bok', 'root', 'root-u-kn',"
                " 'en-u-kn\\0', 'en-Latn-Latn', 'en-US-GB', 'en-t-ja-t-ko', 'Latn', 'en-GB-oed', 'i-klingon', 'x-private', 'de-DE-1901-1901',"
                " '\\u00e9n'].every(t => failure(() => used(t)) === 'RangeError: invalid language tag: ' + t.split('\\0')[0])"));
}

static void reads_in_the_order_of_the_standard(void)
{
    CHECK(holds("var log = [];"
                "var text = name => ({ toString() { log.push(name); return name === 'locale' ? 'en' : name; } });"
                "var options = new Proxy({}, { get(target, key) { log.push(key); } });"
                "String.prototype.localeCompare.call(text('this'), text('that'), [text('locale')], options);"
                "log.join() === 'this,that,locale,usage,localeMatcher,collation,numeric,caseFirst,sensitivity,ignorePunctuation'"));
    CHECK(holds("var log = []; failure(() => used(['en', 'x'], new Proxy({}, { get(target, key) { log.push(key); } }))) && log.length === 0"));
}

static void throws_as_bun_does(void)
{
    CHECK(holds("failure(() => String.prototype.localeCompare.call(null, 'a')) === 'TypeError: String.prototype.localeCompare requires that |this| not be null or undefined'"));
    CHECK(holds("failure(() => 'a'.localeCompare(Symbol())).startsWith('TypeError')"));
    CHECK(holds("failure(() => used(null)).startsWith('TypeError') && failure(() => used(undefined, null)).startsWith('TypeError')"));
    CHECK(holds("[[5], ['de', 5], [Symbol()], [undefined]].every(l => failure(() => used(l)) === 'TypeError: locale value must be a string or object')"));
    CHECK(holds("failure(() => used(undefined, { usage: 'x' })) === 'RangeError: usage must be either \"sort\" or \"search\"'"));
    CHECK(holds("failure(() => used(undefined, { usage: null })) === 'RangeError: usage must be either \"sort\" or \"search\"'"));
    CHECK(holds("failure(() => used(undefined, { localeMatcher: 'x' })) === 'RangeError: localeMatcher must be either \"lookup\" or \"best fit\"'"));
    CHECK(holds("['', 'x', '!!', 'abc-', 'abcdefghi'].every(c => failure(() => used(undefined, { collation: c })) === 'RangeError: collation is not a well-formed collation value')"));
    CHECK(holds("failure(() => used(undefined, { caseFirst: 'x' })) === 'RangeError: caseFirst must be either \"upper\", \"lower\", or \"false\"'"));
    CHECK(holds("failure(() => used(undefined, { sensitivity: 'x' })) === 'RangeError: sensitivity must be either \"base\", \"accent\", \"case\", or \"variant\"'"));
    CHECK(holds("[['usage', 'sort'], ['localeMatcher', 'lookup'], ['collation', 'abc'], ['caseFirst', 'upper'], ['sensitivity', 'base']].every(([name, value]) => "
                "['\\0', '\\0x'].every(end => failure(() => used(undefined, { [name]: value + end })).startsWith(`RangeError: ${name} `)))"));
    CHECK(holds("var reads = 0; var error = new Error('en'); error.toString = () => { throw new Error('text'); };"
                "Object.defineProperty(error, 'message', { get() { reads++; return 'en'; } });"
                "failure(() => used([error])) === 'Error: text' && failure(() => used('en', { usage: error })) === 'Error: text' && reads === 0"));
    CHECK(holds("failure(() => used(undefined, { sensitivity: Symbol() })).startsWith('TypeError')"));
    CHECK(holds("['usage', 'localeMatcher', 'collation', 'numeric', 'caseFirst', 'sensitivity', 'ignorePunctuation'].every(name => "
                "failure(() => used(undefined, { get [name]() { throw new Error(name); } })) === 'Error: ' + name)"));
    CHECK(holds("failure(() => used({ get length() { throw new Error('length'); } })) === 'Error: length'"));
    CHECK(holds("failure(() => used({ length: 1, get 0() { throw new Error('first'); } })) === 'Error: first'"));
    CHECK(holds("failure(() => used([{ toString() { throw new Error('tag'); } }])) === 'Error: tag'"));
    CHECK(holds("failure(() => 'a'.localeCompare({ toString() { throw new Error('that'); } }, 'x')) === 'Error: that'"));
}

RUN_TESTS(
    { "replaces the function", replaces_the_function },
    { "passes the text in its encoding", passes_the_text_in_its_encoding },
    { "turns options into settings", turns_options_into_settings },
    { "asks for the locale", asks_for_the_locale },
    { "takes the tags that bun takes", takes_the_tags_that_bun_takes },
    { "reads in the order of the standard", reads_in_the_order_of_the_standard },
    { "throws as bun does", throws_as_bun_does })
