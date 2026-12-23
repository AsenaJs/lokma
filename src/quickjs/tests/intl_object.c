#include "harness.h"
#include "../glue/collation.c"
#include "../glue/intl_format.c"
#include "../glue/intl_object.c"

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static size_t answer_bytes(const char *text, size_t length, uint8_t *out, size_t capacity)
{
    if (length <= capacity)
        memcpy(out, text, length);
    return length;
}

static size_t answer(const char *text, uint8_t *out, size_t capacity)
{
    return answer_bytes(text, strlen(text), out, capacity);
}

size_t Bun__intlFormatNumber(const IntlFormatNumber *o, const uint8_t *text, size_t length, uint8_t *out, size_t capacity)
{
    char line[512];
    snprintf(line, sizeof(line), "%.*s|style=%d|frac=%d-%d", (int)length, text, o->style, o->minimum_fraction, o->maximum_fraction);
    return answer(line, out, capacity);
}

size_t Bun__intlNumberParts(const IntlFormatNumber *o, const uint8_t *text, size_t length, uint8_t *out, size_t capacity)
{
    char line[512];
    int size = snprintf(line, sizeof(line), "integer%c%.*s%cliteral%cé%c", 0, min_int(length, 400), text, 0, 0, 0);
    return answer_bytes(line, size, out, capacity);
}

uint8_t Bun__intlCurrencyDigits(const uint8_t *code)
{
    return code[0] == 'J' ? 0 : 2;
}

int64_t Bun__intlZone(const uint8_t *name, size_t length)
{
    return length == 3 && !memcmp(name, "utc", 3) ? 7 : -1;
}

int64_t Bun__intlZoneOfProcess(void)
{
    return 3;
}

size_t Bun__intlZoneName(int64_t zone, uint8_t *out, size_t capacity)
{
    return answer(zone == 7 ? "UTC" : "Europe/Istanbul", out, capacity);
}

size_t Bun__intlFormatDate(const IntlFormatDate *o, double ms, int64_t zone, uint8_t *out, size_t capacity)
{
    char line[256];
    snprintf(line, sizeof(line), "%.0f zone=%d", ms, (int)zone);
    return answer(line, out, capacity);
}

size_t Bun__intlDateParts(const IntlFormatDate *o, double ms, int64_t zone, uint8_t *out, size_t capacity)
{
    char line[256];
    int size = snprintf(line, sizeof(line), "year%c%.0f%c", 0, ms, 0);
    return answer_bytes(line, size, out, capacity);
}

size_t Bun__intlNumberRange(const IntlFormatNumber *o, const uint8_t *start, size_t start_length, const uint8_t *end, size_t end_length, bool is_parts, uint8_t *out, size_t capacity)
{
    char line[512];
    int size = is_parts
        ? snprintf(line, sizeof(line), "integer%c%.*s%cstartRange%cinteger%c%.*s%cendRange%c", 0, (int)start_length, start, 0, 0, 0, (int)end_length, end, 0, 0)
        : snprintf(line, sizeof(line), "%.*s..%.*s", (int)start_length, start, (int)end_length, end);
    return answer_bytes(line, size, out, capacity);
}

size_t Bun__intlDateRange(const IntlFormatDate *o, double start, double end, int64_t zone, bool is_parts, uint8_t *out, size_t capacity)
{
    char line[256];
    int size = is_parts ? snprintf(line, sizeof(line), "year%c%.0f%cshared%c", 0, start, 0, 0)
                        : snprintf(line, sizeof(line), "%.0f..%.0f zone=%d", start, end, (int)zone);
    return answer_bytes(line, size, out, capacity);
}

void Bun__intlResolvedDate(const IntlFormatDate *options, IntlFormatDate *out)
{
    *out = *options;
    if (out->hour && !out->hour_cycle)
        out->hour_cycle = INTL_FORMAT_H12;
}

size_t Bun__intlSupported(bool currencies, uint8_t *out, size_t capacity)
{
    static const char currency_list[] = "EUR\0USD";
    static const char zone_list[] = "Europe/Istanbul";
    return currencies ? answer_bytes(currency_list, sizeof(currency_list), out, capacity)
                      : answer_bytes(zone_list, sizeof(zone_list), out, capacity);
}

size_t Bun__intlDateZoneName(double ms, uint8_t *out, size_t capacity)
{
    return answer("UTC", out, capacity);
}

int32_t Bun__mapCaseUTF16(uint32_t language, bool to_upper, const uint16_t *text, int32_t length, uint16_t *out, int32_t capacity)
{
    return 0;
}

int32_t Bun__collatorCompareUTF8(uint32_t settings, const uint8_t *a, size_t a_length, const uint8_t *b, size_t b_length)
{
    int order = memcmp(a, b, a_length < b_length ? a_length : b_length);
    return order < 0 ? -1 : order > 0 ? 1 : (a_length > b_length) - (a_length < b_length);
}

int32_t Bun__collatorCompareUTF16(uint32_t settings, const uint16_t *a, size_t a_length, const uint16_t *b, size_t b_length)
{
    return 16;
}

size_t Bun__intlDisplayName(uint8_t language, const uint8_t *key, size_t length, uint8_t *out, size_t capacity)
{
    if (length != 9 || memcmp(key, "region;US", 9))
        return SIZE_MAX;
    return answer(language ? "Amerika" : "United States", out, capacity);
}

size_t Bun__intlCollationKey(uint8_t language, const uint16_t *text, size_t length, uint16_t *out, size_t capacity)
{
    return SIZE_MAX;
}

bool lk_builtins_init(JSContext *context)
{
    return true;
}

int32_t lk_builtin_module_id(const char *name, size_t length)
{
    return length == 13 && !memcmp(name, "internal:intl", 13) ? 0 : -1;
}

LkValue lk_builtin_module(JSContext *context, uint32_t id)
{
    return js("((intl, displayName, brand) => { intl.Named = { of: key => displayName('en', key), in: displayName, brand }; })");
}

static void makes_the_object(void)
{
    LkValue intl = lk_intl_object(ctx);
    CHECK(intl != LK_EMPTY);
    give("Intl", intl);
    CHECK(holds("globalThis.failure = f => { try { f(); } catch (e) { return `${e.name}: ${e.message}`; } return 'nothing'; }; true"));
    CHECK(holds("Reflect.ownKeys(Intl).map(String).join() === 'getCanonicalLocales,supportedValuesOf,Collator,DateTimeFormat,NumberFormat,Named,Symbol(Symbol.toStringTag)'"));
    CHECK(holds("String(Intl) === '[object Intl]' && [Intl.Collator, Intl.DateTimeFormat, Intl.NumberFormat].map(f => f.name + f.length).join() === 'Collator0,DateTimeFormat0,NumberFormat0'"));
    CHECK(holds("var d = Object.getOwnPropertyDescriptor(Intl.NumberFormat, 'prototype'); !d.writable && !d.enumerable && !d.configurable"));
    CHECK(holds("Intl.NumberFormat.prototype.constructor === Intl.NumberFormat && String(new Intl.NumberFormat()) === '[object Intl.NumberFormat]'"));
    CHECK(holds("var g = Object.getOwnPropertyDescriptor(Intl.DateTimeFormat.prototype, 'format'); g.configurable && !g.enumerable && g.get.name === 'get format' && g.set === undefined"));
}

static void formats(void)
{
    CHECK(holds("var n = new Intl.NumberFormat('en-US'); n.format === n.format && n.format.name === '' && n.format.length === 1"));
    CHECK(holds("[1, -0, 10n ** 25n, ' 1.50 ', '+2.5e3', '0x10', '', '1_000', 'Infinity', '1e400', '-1e-400', null, undefined, {}].map(v => n.format(v).split('|')[0]).join() === '1,-0,10000000000000000000000000,1.50,2.5e3,16,0,NaN,Infinity,Infinity,-0,0,NaN,NaN'"));
    CHECK(holds("JSON.stringify(n.formatToParts('12345678901234567890.5')) === '[{\"type\":\"integer\",\"value\":\"12345678901234567890.5\"},{\"type\":\"literal\",\"value\":\"é\"}]'"));
    CHECK(holds("['0x20000000000001', ' 0b100000000000000000000000000000000000000000000000000001 ', '0o400000000000000001', '0xg', '-0x10'].map(v => n.format(v).split('|')[0]).join() === '9007199254740993,9007199254740993,9007199254740993,NaN,NaN' && n.format('0x' + 'f'.repeat(300)).split('|')[0].length === 362 && n.formatToParts('0X20000000000001')[0].value === '9007199254740993'"));
    CHECK(holds("failure(() => n.format(Symbol())).startsWith('TypeError') && failure(() => n.format({ valueOf() { throw new RangeError('x'); } })) === 'RangeError: x'"));
    CHECK(holds("var d = new Intl.DateTimeFormat('en', { timeZone: 'utc' }); d.format(5.9) === '5 zone=7' && d.format(new Date(7)) === '7 zone=7' && d.format('8') === '8 zone=7' && d.format.length === 1"));
    CHECK(holds("Number(d.format().split(' ')[0]) > 1.7e12 && d.formatToParts(3)[0].value === '3'"));
    CHECK(holds("[NaN, 'x', 8.64e15 + 2].every(v => failure(() => d.format(v)) === 'RangeError: date value is not finite in DateTimeFormat format()')"));
    CHECK(holds("var c = new Intl.Collator(); c.compare === c.compare && c.compare.length === 2 && c.compare('a', 'b') === -1 && c.compare('é', 'e') === 16 && ['b', 'a'].sort(c.compare).join() === 'a,b'"));
}

static void resolves_options(void)
{
    CHECK(holds("JSON.stringify(new Intl.NumberFormat().resolvedOptions()) === '{\"locale\":\"en-US\",\"numberingSystem\":\"latn\",\"style\":\"decimal\",\"minimumIntegerDigits\":1,\"minimumFractionDigits\":0,\"maximumFractionDigits\":3,\"useGrouping\":\"auto\",\"notation\":\"standard\",\"signDisplay\":\"auto\",\"roundingIncrement\":1,\"roundingMode\":\"halfExpand\",\"roundingPriority\":\"auto\",\"trailingZeroDisplay\":\"auto\"}'"));
    CHECK(holds("var o = new Intl.NumberFormat('en', { style: 'currency', currency: 'eur', currencyDisplay: 'code', useGrouping: false }).resolvedOptions(); o.locale === 'en' && o.currency === 'EUR' && o.currencyDisplay === 'code' && o.currencySign === 'standard' && o.useGrouping === false"));
    CHECK(holds("var o = new Intl.NumberFormat('de-DE-u-nu-latn', { notation: 'compact' }).resolvedOptions(); o.locale === 'en-US' && o.compactDisplay === 'short' && o.useGrouping === 'min2' && o.roundingPriority === 'morePrecision' && o.maximumSignificantDigits === 2"));
    CHECK(holds("var o = new Intl.DateTimeFormat('en-US-u-hc-h23-ca-gregory', { hour: 'numeric', timeZone: 'utc' }).resolvedOptions(); JSON.stringify(o) === '{\"locale\":\"en-US-u-ca-gregory-hc-h23\",\"calendar\":\"gregory\",\"numberingSystem\":\"latn\",\"timeZone\":\"UTC\",\"hourCycle\":\"h23\",\"hour12\":false,\"hour\":\"numeric\"}'"));
    CHECK(holds("new Intl.DateTimeFormat('en-u-hc-h23', { hour12: true }).resolvedOptions().locale === 'en'"));
    CHECK(holds("JSON.stringify(new Intl.Collator().resolvedOptions()) === '{\"locale\":\"en-US\",\"usage\":\"sort\",\"sensitivity\":\"variant\",\"ignorePunctuation\":false,\"collation\":\"default\",\"numeric\":false,\"caseFirst\":\"false\"}'"));
    CHECK(holds("var o = new Intl.Collator('de-u-kn-kf-upper', { sensitivity: 'base' }).resolvedOptions(); o.locale === 'en-US-u-kf-upper-kn' && o.numeric && o.caseFirst === 'upper' && o.sensitivity === 'base'"));
    CHECK(holds("new Intl.Collator('en-u-kn', { numeric: false }).resolvedOptions().locale === 'en'"));
    CHECK(holds("['en-GB', 'en-Latn', 'EN', 'en-US-x-a', 'de-US', 'tr', 'tr-TR', 'tr-Latn-TR', 'tr-CY', 'tur'].map(l => new Intl.NumberFormat(l).resolvedOptions().locale).join() === 'en,en,en,en-US,en-US,tr,tr-TR,tr-TR,tr,tr'"));
    CHECK(holds("Intl.getCanonicalLocales('aar-x-private')[0] === 'aa-x-private'"));
}

static void works_without_new(void)
{
    CHECK(holds("Intl.NumberFormat() instanceof Intl.NumberFormat && Intl.DateTimeFormat('en') instanceof Intl.DateTimeFormat && Intl.Collator().compare('a', 'a') === 0"));
    CHECK(holds("var o = Object.create(Intl.NumberFormat.prototype); var r = Intl.NumberFormat.call(o, 'en', { style: 'percent' }); r === o && Object.getOwnPropertySymbols(o).map(String).join() === 'Symbol(IntlLegacyConstructedSymbol)' && o.format(2) === '2|style=1|frac=0-0' && o.resolvedOptions().style === 'percent'"));
    CHECK(holds("failure(() => o.formatToParts(1)).startsWith('TypeError')"));
    CHECK(holds("class Money extends Intl.NumberFormat { twice(n) { return this.format(2 * n); } }; var m = new Money('en'); m instanceof Money && m.twice(2).startsWith('4|')"));
    CHECK(holds("failure(() => Intl.NumberFormat.prototype.format) === 'TypeError: Intl.NumberFormat.prototype.format called on value that\\'s not a NumberFormat'"));
    CHECK(holds("failure(() => Intl.DateTimeFormat.prototype.resolvedOptions.call({})).startsWith('TypeError') && failure(() => Object.getOwnPropertyDescriptor(Intl.Collator.prototype, 'compare').get.call(new Intl.NumberFormat())).startsWith('TypeError')"));
}

static void takes_the_prototype_of_the_other_realm(void)
{
    JSContext *other = lk_context_create(rt, NULL);
    CHECK(other != NULL);
    JSValue target = JS_Eval(other, "(function () {})", 16, "other.js", JS_EVAL_TYPE_GLOBAL);
    CHECK(!JS_IsException(target) && JS_SetPropertyStr(ctx, target, "prototype", JS_NewInt32(ctx, 1)) >= 0);
    give("target", lk_own(ctx, target));
    CHECK(holds("globalThis.made = Reflect.construct(Intl.NumberFormat, [], target); !(made instanceof Intl.NumberFormat)"));
    LkValue intl = lk_intl_object(other);
    CHECK(intl != LK_EMPTY && intl == lk_intl_object(other));
    give("other", intl);
    CHECK(holds("made instanceof other.NumberFormat && made.constructor === other.NumberFormat && other !== Intl"));
    CHECK(holds("delete globalThis.made && delete globalThis.target && delete globalThis.other"));
    lk_context_destroy(other);
}

static void canonicalizes_locales(void)
{
    CHECK(holds("Intl.getCanonicalLocales(['EN-us', 'iw', 'sh', 'tl', 'cmn', 'en-u-kn-true-ca-gregory', 'und-x-a', 'de-DD', 'en-us']).join() === 'en-US,he,sh,tl,cmn,en-u-ca-gregory-kn,und-x-a,de-DE'"));
    CHECK(holds("Intl.getCanonicalLocales('en-US-u-ca-islamicc-tz-cnckg-ms-imperial-ks-primary')[0] === 'en-US-u-ca-islamic-civil-ks-level1-ms-uksystem-tz-cnsha'"));
    CHECK(holds("Intl.getCanonicalLocales(['en-u-foo-foo', 'en-u-foo', 'en-u-foo-bar-foo']).join() === 'en-u-foo,en-u-bar-foo'"));
    CHECK(holds("Intl.getCanonicalLocales('ZH-hant-tw-u-foo-nu-latn-a-bb-x-U-CC')[0] === 'zh-Hant-TW-a-bb-u-foo-nu-latn-x-u-cc'"));
    CHECK(holds("Intl.getCanonicalLocales('de-1996-1901-t-en-h0-hybrid')[0] === 'de-1901-1996-t-en-h0-hybrid' && Intl.getCanonicalLocales().length === 0"));
    CHECK(holds("failure(() => Intl.getCanonicalLocales('x')) === 'RangeError: invalid language tag: x' && failure(() => Intl.getCanonicalLocales([1])).startsWith('TypeError')"));
    CHECK(holds("Intl.DateTimeFormat.supportedLocalesOf(['de', 'EN-gb', 'en-u-nu-arab', 'xx', 'tr-TR']).join() === 'en-GB,en-u-nu-arab,tr-TR'"));
    CHECK(holds("Intl.NumberFormat.supportedLocalesOf('en', { localeMatcher: 'lookup' }).length === 1 && failure(() => Intl.Collator.supportedLocalesOf('en', { localeMatcher: 'x' })).startsWith('RangeError')"));
}

static void formats_ranges(void)
{
    CHECK(holds("Object.getOwnPropertyNames(Intl.NumberFormat.prototype).join() === 'format,formatRange,formatRangeToParts,formatToParts,resolvedOptions,constructor' && Object.getOwnPropertyNames(Intl.DateTimeFormat.prototype).join() === 'format,formatRange,formatRangeToParts,formatToParts,resolvedOptions,constructor'"));
    CHECK(holds("var n = new Intl.NumberFormat(), d = new Intl.DateTimeFormat(); [n.formatRange, n.formatRangeToParts, d.formatRange, d.formatRangeToParts].every(f => f.length === 2)"));
    CHECK(holds("n.formatRange(1, -0) === '1..-0' && n.formatRange(' 0x10 ', 10n ** 20n) === '16..100000000000000000000'"));
    CHECK(holds("JSON.stringify(n.formatRangeToParts(1, 2)) === '[{\"type\":\"integer\",\"value\":\"1\",\"source\":\"startRange\"},{\"type\":\"integer\",\"value\":\"2\",\"source\":\"endRange\"}]'"));
    CHECK(holds("[[undefined, 1], [1, undefined]].every(a => failure(() => n.formatRange(...a)) === 'TypeError: start or end is undefined' && failure(() => d.formatRangeToParts(...a)) === 'TypeError: startDate or endDate is undefined')"));
    CHECK(holds("[[NaN, 1], [1, 'x']].every(a => failure(() => n.formatRange(...a)) === 'RangeError: Passed numbers are out of range')"));
    CHECK(holds("[[NaN, 1], [1, 9e15]].every(a => failure(() => d.formatRange(...a)) === 'RangeError: Passed date is out of range')"));
    CHECK(holds("d.formatRange(1.5, new Date(2)).startsWith('1..2 zone=') && d.formatRangeToParts(3, 4)[0].source === 'shared'"));
    CHECK(holds("var read = []; var one = { valueOf() { read.push(1); return NaN; } }, two = { valueOf() { read.push(2); return 1; } }; failure(() => d.formatRange(one, two)); read.join() === '1,2'"));
    CHECK(holds("failure(() => Intl.NumberFormat.prototype.formatRange.call({}, 1, 2)) === 'TypeError: Intl.NumberFormat.prototype.formatRange called on value that\\'s not a NumberFormat'"));
    CHECK(holds("failure(() => Intl.DateTimeFormat.prototype.formatRangeToParts.call(n)) === 'TypeError: Intl.DateTimeFormat.prototype.formatRangeToParts called on value that\\'s not a DateTimeFormat'"));
    CHECK(holds("failure(() => n.formatRange(Symbol(), 1)).startsWith('TypeError') && failure(() => d.formatRange(1, 2n)).startsWith('TypeError')"));
    CHECK(holds("var o = new Intl.NumberFormat('en', { style: 'unit', unit: 'mile-per-hour', unitDisplay: 'narrow' }).resolvedOptions(); o.style === 'unit' && o.unit === 'mile-per-hour' && o.unitDisplay === 'narrow' && Object.keys(o).slice(2, 6).join() === 'style,unit,unitDisplay,minimumIntegerDigits'"));
    CHECK(holds("new Intl.NumberFormat('en', { style: 'unit', unit: 'year' }).resolvedOptions().unit === 'year' && !('unit' in new Intl.NumberFormat('en', { unit: 'year' }).resolvedOptions())"));
}

static void asks_the_module(void)
{
    CHECK(holds("Intl.Named.of('region;US') === 'United States' && Intl.Named.of('region;XX') === undefined"));
    CHECK(holds("var made = { toString() { throw new Error('asked'); } }; Intl.Named.brand(made, 'en-gb'); Intl.getCanonicalLocales(made).join() === 'en-GB' && Intl.getCanonicalLocales(['tr', made]).join() === 'tr,en-GB'"));
    CHECK(holds("Reflect.ownKeys(made).join() === 'toString' && Intl.getCanonicalLocales({ length: 1, 0: 'de' }).join() === 'de'"));
    CHECK(holds("Intl.getCanonicalLocales(new Proxy(made, { getOwnPropertyDescriptor() { throw new Error('asked'); } })).length === 0"));
}

static void lists_supported_values(void)
{
    CHECK(holds("Intl.supportedValuesOf('currency').join() === 'EUR,USD' && Intl.supportedValuesOf('timeZone').join() === 'Europe/Istanbul'"));
    CHECK(holds("Intl.supportedValuesOf('calendar').join() === 'gregory' && Intl.supportedValuesOf('numberingSystem').join() === 'latn' && Intl.supportedValuesOf('collation').length === 0"));
    CHECK(holds("var u = Intl.supportedValuesOf('unit'); u.length === 45 && u[0] === 'acre' && u[44] === 'year'"));
    CHECK(holds("failure(() => Intl.supportedValuesOf('x')) === 'RangeError: Unknown key for Intl.supportedValuesOf' && failure(() => Intl.supportedValuesOf()).startsWith('RangeError')"));
}

RUN_TESTS(
    { "makes the object", makes_the_object },
    { "formats", formats },
    { "resolves options", resolves_options },
    { "works without new", works_without_new },
    { "takes the prototype of the other realm", takes_the_prototype_of_the_other_realm },
    { "canonicalizes locales", canonicalizes_locales },
    { "formats ranges", formats_ranges },
    { "asks the module", asks_the_module },
    { "lists supported values", lists_supported_values })
