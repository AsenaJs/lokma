#include "harness.h"
#include "../glue/collation.c"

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

/// Stands for a language with its own letters: `z` goes before every other unit.
size_t Bun__intlCollationKey(uint8_t language, const uint16_t *text, size_t length, uint16_t *out, size_t capacity)
{
    if (length <= capacity)
        for (size_t i = 0; i < length; i++)
            out[i] = text[i] == 'z' ? 1 : text[i];
    return length;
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
    CHECK(holds("used('de', { sensitivity: 'base' }) === 1"));
    CHECK(holds("used('tr') === 0 && used('tr-TR', { sensitivity: 'base' }) === 1 && width === 16"));
    CHECK(holds("'z'.localeCompare('a', 'tr') === -1 && 'z'.localeCompare('a') === 1 && 'z'.localeCompare('a', ['de', 'tr']) === 1"));
    CHECK(holds("var z = 'z'.repeat(10000); z.localeCompare(z + 'a', 'tr') === -1"));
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

static void follows_the_locale(void)
{
    CHECK(holds("used('en-u-kn') === 8 && used('en-u-kn-true') === 8 && used('en-u-kn-yes') === 8 && used('en-u-attr-kn') === 8"));
    CHECK(holds("used('en-u-kn-false') === 0 && used('en-u-kn-abc') === 0 && used('en-u-kn-true-foo') === 0"));
    CHECK(holds("used('en-u-kf-upper') === 0x10 && used('en-u-kf-lower') === 0x20 && used('en-u-kf') === 0"));
    CHECK(holds("used('en-u-kn', { numeric: false }) === 0 && used('en-u-kf-upper', { caseFirst: 'lower' }) === 0x20"));
    CHECK(holds("used('EN-U-KN') === 8 && used('en-u-kn-kn-false') === 8 && used('en-t-abc-u-kn') === 8"));
    CHECK(holds("used('en-u-ks-level1') === 0 && used('de-CH-u-kn-x-u-kf') === 8"));
    CHECK(holds("used(['xx', 'en-u-kn']) === 8 && used(['de', 'en-u-kn']) === 0 && used('xx-u-kn') === 0 && used('und-u-kn') === 0"));
    CHECK(holds("used('en-u-kn-abc-kn-true') === 0 && used('en-u-kn-true-foo-kn') === 0 && used('en-u-kf-abc-kf-upper') === 0 && used('en-u-kf-kf-upper') === 0"));
    CHECK(holds("used('en-u-co-co-emoji') === 0 && used('en-u-co-abc-def-co-emoji') === 0 && used('en-u-co-abc-co-emoji') === 0"));
    CHECK(holds("['eng', 'deu', 'spa', 'nob', 'zho', 'zul', 'adp', 'in', 'ji', 'mo'].every(l => used(l + '-u-kn') === 8) && ['cmn', 'arb', 'jw'].every(l => used(l + '-u-kn') === 0)"));
    CHECK(holds("used('tha') === 0x40 && failure(() => used('deu-u-co-phonebk')).endsWith('\"phonebk\"')"));
    CHECK(holds("used(['xx-u-kn', 'en']) === 0 && used('iw-u-kn') === 8"));
    CHECK(holds("used('fr-CA') === 0x80 && used('FR-ca') === 0x80 && used('fra-CA') === 0x80 && used(['xx', 'fr-CA']) === 0x80"));
    CHECK(holds("used('fr') === 0 && used('fr-Latn-CA') === 0 && used('fr-124') === 0 && used('en-CA') === 0 && used(['en', 'fr-CA']) === 0"));
    CHECK(holds("used('th') === 0x40 && used('th', { ignorePunctuation: false }) === 0"));
    CHECK(holds("used({ length: 1, 0: 'en-u-kn' }) === 8 && used({ length: 3, 2: 'en-u-kn' }) === 8 && used({ length: 0, 0: 'x' }) === 0"));
    CHECK(holds("used(5) === 0 && used(true) === 0 && used({}) === 0"));
    CHECK(holds("used([{ toString: () => 'en-u-kn' }]) === 8"));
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

static void refuses_a_collation_without_a_table(void)
{
    CHECK(holds("[['en', 'emoji'], ['en', 'eor'], ['de', 'phonebk'], ['es', 'trad'], ['zh', 'pinyin'], ['ko', 'searchjl']].every(([l, c]) => "
                "failure(() => used(l, { collation: c })) === `RangeError: Lokma has no table for the collation \"${c}\"` && "
                "failure(() => used(`${l}-u-co-${c}`)) === `RangeError: Lokma has no table for the collation \"${c}\"`)"));
    CHECK(holds("used('en', { collation: 'phonebk' }) === 0 && used('en-u-co-phonebk') === 0 && used('de', { collation: 'PHONEBK' }) === 0"));
    CHECK(holds("used('en-u-co-search') === 0 && used('en-u-co-standard') === 0 && used('en', { collation: 'abc-defgh' }) === 0"));
    CHECK(holds("used('de-u-co-phonebk', { usage: 'search' }) === 0x100 && used('en', { usage: 'search', collation: 'emoji' }) === 0x100"));
    CHECK(holds("failure(() => used('de-u-co-phonebk', { collation: 'eor' })).endsWith('\"eor\"')"));
    CHECK(holds("failure(() => used('en-u-co-emoji', { collation: 'abc' })).endsWith('\"emoji\"')"));
    CHECK(holds("failure(() => used('en-u-co-eor-co-emoji')).endsWith('\"eor\"')"));
}

RUN_TESTS(
    { "replaces the function", replaces_the_function },
    { "passes the text in its encoding", passes_the_text_in_its_encoding },
    { "turns options into settings", turns_options_into_settings },
    { "follows the locale", follows_the_locale },
    { "takes the tags that bun takes", takes_the_tags_that_bun_takes },
    { "reads in the order of the standard", reads_in_the_order_of_the_standard },
    { "throws as bun does", throws_as_bun_does },
    { "refuses a collation without a table", refuses_a_collation_without_a_table })
