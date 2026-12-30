#include "harness.h"
#include "../glue/intl_format.c"

size_t Bun__intlLeftOut(uint8_t *out, size_t capacity)
{
    return 0;
}

void Bun__WTFStringImpl__destroy(LkStringImpl *impl)
{
    free(impl);
}

static size_t answer(const char *text, uint8_t *out, size_t capacity)
{
    size_t length = strlen(text);
    if (length <= capacity)
        memcpy(out, text, length);
    return length;
}

/// The number of the first tag is its first letter, and `xx` cannot be resolved. `asked` says what came.
uint32_t Bun__intlResolveLocale(const IntlFormatRequest *request, uint8_t *hour_cycle)
{
    char line[512];
    size_t length = 0;
    for (size_t i = 0; i < request->length && length < 400; i++)
        line[length++] = request->tags[i] ? request->tags[i] : ',';
    snprintf(line + length, sizeof(line) - length, "|%s|%s|%d|%d|%d", request->numbering, request->calendar, request->keywords, request->hour_cycle, request->has_hour12);
    give("asked", lk_own(ctx, JS_NewString(ctx, line)));
    if (!strncmp(line, "xx,", 3))
        return UINT32_MAX;
    if (!request->has_hour12 && !*hour_cycle && strstr(line, "-hc-h24"))
        *hour_cycle = INTL_FORMAT_H24;
    return request->length ? request->tags[0] : 1;
}

size_t Bun__intlFormatNumber(const IntlFormatNumber *o, const uint8_t *text, size_t length, bool is_double, uint8_t *out, size_t capacity)
{
    char line[512];
    snprintf(line, sizeof(line), "%.*s style=%d display=%d accounting=%d notation=%d compact=%d group=%d sign=%d mode=%d digits=%d strip=%d int=%d frac=%d-%d sig=%d-%d currency=%.3s increment=%d",
        (int)length, text, o->style, o->currency_display, o->accounting, o->notation, o->compact_long, o->grouping, o->sign_display,
        o->rounding_mode, o->digits, o->strip_if_integer, o->minimum_integer, o->minimum_fraction, o->maximum_fraction,
        o->minimum_significant, o->maximum_significant, o->currency, o->rounding_increment);
    size_t written = strlen(line);
    snprintf(line + written, sizeof(line) - written, " unit=%d/%d as=%d", o->unit, o->per_unit, o->unit_display);
    return answer(line, out, capacity);
}

uint8_t Bun__intlCurrencyDigits(const uint8_t *code)
{
    return code[0] == 'J' ? 0 : 2;
}

int64_t Bun__intlZone(const uint8_t *name, size_t length)
{
    return length == 3 && !memcmp(name, "UTC", 3) ? 7 : -1;
}

int64_t Bun__intlZoneOfProcess(void)
{
    return 3;
}

size_t Bun__intlFormatDate(const IntlFormatDate *o, double ms, int64_t zone, uint8_t *out, size_t capacity)
{
    char line[256];
    snprintf(line, sizeof(line), "ms=%.0f zone=%d era=%d weekday=%d date=%d/%d/%d time=%d:%d:%d period=%d fraction=%d name=%d cycle=%d style=%d,%d",
        ms, (int)zone, o->era, o->weekday, o->year, o->month, o->day, o->hour, o->minute, o->second, o->day_period, o->fraction_digits,
        o->zone_name, o->hour_cycle, o->date_style, o->time_style);
    return answer(line, out, capacity);
}

static int32_t given_offset;

bool Bun__offsetFromZoneFiles(int64_t time, int32_t *seconds)
{
    if (!given_offset)
        return false;
    *seconds = given_offset;
    return true;
}

size_t Bun__intlDateZoneName(double ms, uint8_t *out, size_t capacity)
{
    return answer(ms < 0 ? "Before" : "Türkiye Standard Time", out, capacity);
}

int32_t Bun__mapCaseUTF16(uint32_t language, bool to_upper, const uint16_t *text, int32_t length, uint16_t *out, int32_t capacity)
{
    int32_t needed = length * 20;
    if (needed > capacity)
        return needed;
    for (int32_t i = 0; i < needed; i++)
        out[i] = i % 20 ? text[i / 20] : (to_upper ? 'A' : 'a') + language;
    return needed;
}

static void define_helpers(void)
{
    CHECK(holds("globalThis.failure = f => { try { f(); } catch (e) { return `${e.name}: ${e.message}`; } return 'nothing'; }; true"));
    CHECK(holds("globalThis.number = (options, value = 1) => value.toLocaleString('en-US', options); true"));
    CHECK(holds("globalThis.date = (options, method = 'toLocaleString', locales) => new Date(5)[method](locales, options); true"));
    CHECK(holds("globalThis.log = f => { const read = []; f(new Proxy({}, { get(_, key) { read.push(key); } })); return read.join(); }; true"));
}

static void replaces_the_functions(void)
{
    setenv("ICU_DATA", "_nowhere", 1);
    CHECK(intl_format_install(ctx));
    CHECK(!intl_format_install(ctx));
    define_helpers();
    CHECK(holds("[Number.prototype.toLocaleString, BigInt.prototype.toLocaleString, Date.prototype.toLocaleString, Date.prototype.toLocaleDateString, Date.prototype.toLocaleTimeString, String.prototype.toLocaleUpperCase, String.prototype.toLocaleLowerCase].map(f => f.name + f.length).join() === 'toLocaleString0,toLocaleString0,toLocaleString0,toLocaleDateString0,toLocaleTimeString0,toLocaleUpperCase0,toLocaleLowerCase0'"));
    CHECK(holds("var d = Object.getOwnPropertyDescriptor(Number.prototype, 'toLocaleString'); d.writable && d.configurable && !d.enumerable"));
}

static void takes_the_offset_of_the_host(void)
{
    given_offset = 5 * 60 * 60 + 30 * 60;
    CHECK(holds("new Date(0).getTimezoneOffset() === -330 && new Date(0).getHours() === 5 && new Date(1970, 0, 1, 5, 30).getTime() === 0"));
    given_offset = 0;
}

static void resolves_number_options(void)
{
    CHECK(holds("number().startsWith('1 style=0 display=0 accounting=0 notation=0 compact=0 group=1 sign=0 mode=6 digits=0 strip=0 int=1 frac=0-3 sig=0-0')"));
    CHECK(holds("number({}, -0).startsWith('-0 ') && number({}, 10n ** 30n).startsWith('1' + '0'.repeat(30) + ' ')"));
    CHECK(holds("number({style: 'percent'}).includes('style=1') && number({style: 'percent'}).includes('frac=0-0')"));
    CHECK(holds("number({style: 'currency', currency: 'usd'}).includes('frac=2-2 sig=0-0 currency=USD')"));
    CHECK(holds("number({style: 'currency', currency: 'JPY', currencyDisplay: 'name', currencySign: 'accounting'}).includes('display=3 accounting=1') && number({style: 'currency', currency: 'JPY'}).includes('frac=0-0')"));
    CHECK(holds("number({style: 'currency', currency: 'USD', maximumFractionDigits: 0}).includes('frac=0-0')"));
    CHECK(holds("number({minimumFractionDigits: 4}).includes('frac=4-4') && number({maximumFractionDigits: 1.9}).includes('frac=0-1')"));
    CHECK(holds("number({maximumSignificantDigits: 2}).includes('digits=1') && number({maximumSignificantDigits: 2}).includes('sig=1-2')"));
    CHECK(holds("number({notation: 'compact'}).includes('notation=3 compact=0 group=3') && number({notation: 'compact'}).includes('digits=2 strip=0 int=1 frac=0-0 sig=1-2')"));
    CHECK(holds("number({notation: 'compact', minimumFractionDigits: 1}).includes('digits=0 strip=0 int=1 frac=1-3')"));
    CHECK(holds("number({roundingPriority: 'lessPrecision', roundingMode: 'halfEven', trailingZeroDisplay: 'stripIfInteger'}).includes('mode=8 digits=3 strip=1')"));
    CHECK(holds("number({useGrouping: false}).includes('group=0') && number({useGrouping: ''}).includes('group=0') && number({useGrouping: 'min2'}).includes('group=3') && number({useGrouping: true}).includes('group=2') && number({useGrouping: 'true'}).includes('group=1')"));
    CHECK(holds("number({signDisplay: 'exceptZero', roundingIncrement: 5, maximumFractionDigits: 0}).includes('sign=3') "));
    CHECK(holds("number(undefined, 1.5).startsWith('1.5 ') && (1).toLocaleString().startsWith('1 ') && (1).toLocaleString(['de', 'fr']).startsWith('1 ')"));
}

static void refuses_number_options(void)
{
    CHECK(holds("failure(() => number({style: 'x'})) === 'RangeError: style must be either \"decimal\", \"percent\", \"currency\", or \"unit\"'"));
    CHECK(holds("failure(() => number({style: 'currency'})) === 'TypeError: currency must be a string'"));
    CHECK(holds("failure(() => number({currency: 'US'})) === 'RangeError: currency is not a well-formed currency code'"));
    CHECK(holds("failure(() => number({unit: 'x'})) === 'RangeError: unit is not a well-formed unit identifier'"));
    CHECK(holds("failure(() => number({unit: 'mile-per-hour'})) === 'nothing'"));
    CHECK(holds("number({style: 'unit', unit: 'meter'}).includes('style=3') && number({style: 'unit', unit: 'meter'}).endsWith('unit=25/0 as=0')"));
    CHECK(holds("number({style: 'unit', unit: 'fluid-ounce-per-year', unitDisplay: 'long'}).endsWith('unit=9/45 as=2') && number({style: 'unit', unit: 'acre', unitDisplay: 'narrow'}).endsWith('unit=1/0 as=1')"));
    CHECK(holds("number({unit: 'meter', unitDisplay: 'long'}).endsWith('unit=0/0 as=0') && failure(() => number({style: 'unit'})) === 'TypeError: unit must be a string'"));
    CHECK(holds("['meter-per-', 'per-meter', 'meter-per-second-per-day', 'mete', 'meters', ''].every(unit => failure(() => number({style: 'unit', unit})) === 'RangeError: unit is not a well-formed unit identifier')"));
    CHECK(holds("failure(() => number({minimumIntegerDigits: 0})) === 'RangeError: minimumIntegerDigits is out of range'"));
    CHECK(holds("failure(() => number({minimumFractionDigits: 3, maximumFractionDigits: 1})) === 'RangeError: Computed minimumFractionDigits is larger than maximumFractionDigits'"));
    CHECK(holds("failure(() => number({roundingIncrement: 3})).startsWith('RangeError: roundingIncrement must be one of 1, 2, 5,')"));
    CHECK(holds("failure(() => number({roundingIncrement: 5, maximumSignificantDigits: 2})) === 'TypeError: rounding type is not fraction-digits while roundingIncrement is specified'"));
    CHECK(holds("failure(() => number({roundingIncrement: 5, minimumFractionDigits: 1, maximumFractionDigits: 2})).startsWith('RangeError: maximumFractionDigits and minimumFractionDigits are different')"));
    CHECK(holds("failure(() => number({useGrouping: 'x'})).startsWith('RangeError: useGrouping')"));
    CHECK(holds("failure(() => number({useGrouping: 'auto\\0x'})).startsWith('RangeError: useGrouping')"));
    CHECK(holds("failure(() => number({numberingSystem: 'x'})) === 'RangeError: numberingSystem is not a well-formed numbering system value'"));
    CHECK(holds("failure(() => (1).toLocaleString('x')) === 'RangeError: invalid language tag: x'"));
    CHECK(holds("failure(() => (1).toLocaleString('en', null)).startsWith('TypeError')"));
    CHECK(holds("failure(() => Number.prototype.toLocaleString.call('1')).startsWith('TypeError') && failure(() => BigInt.prototype.toLocaleString.call(1)).startsWith('TypeError')"));
    CHECK(holds("log(options => number(options)) === 'localeMatcher,numberingSystem,style,currency,currencyDisplay,currencySign,unit,unitDisplay,notation,minimumIntegerDigits,minimumFractionDigits,maximumFractionDigits,minimumSignificantDigits,maximumSignificantDigits,roundingIncrement,roundingMode,roundingPriority,trailingZeroDisplay,compactDisplay,useGrouping,signDisplay'"));
}

static void resolves_date_options(void)
{
    CHECK(holds("date() === 'ms=5 zone=3 era=0 weekday=0 date=1/1/1 time=1:1:1 period=0 fraction=0 name=0 cycle=0 style=0,0'"));
    CHECK(holds("date(undefined, 'toLocaleDateString').includes('date=1/1/1 time=0:0:0') && date(undefined, 'toLocaleTimeString').includes('date=0/0/0 time=1:1:1')"));
    CHECK(holds("date({hour: 'numeric'}, 'toLocaleDateString').includes('date=1/1/1 time=1:0:0') && date({year: '2-digit'}, 'toLocaleTimeString').includes('date=2/0/0 time=1:1:1')"));
    CHECK(holds("date({weekday: 'short'}).includes('weekday=2 date=0/0/0 time=0:0:0') && date({month: 'long'}).includes('date=0/5/0 time=0:0:0')"));
    CHECK(holds("date({timeZone: 'UTC', timeZoneName: 'longOffset'}).includes('zone=7') && date({timeZoneName: 'longOffset'}).includes('date=1/1/1 time=1:1:1 period=0 fraction=0 name=4')"));
    CHECK(holds("date({era: 'long', dayPeriod: 'narrow', fractionalSecondDigits: 2}).includes('era=3 weekday=0 date=0/0/0 time=0:0:0 period=1 fraction=2')"));
    CHECK(holds("date({hourCycle: 'h11'}).includes('cycle=1') && date({hourCycle: 'h11', hour12: false}).includes('cycle=3') && date({hour12: true}, 'toLocaleString', 'en-u-hc-h23').includes('cycle=2')"));
    CHECK(holds("date(undefined, 'toLocaleString', ['de-u-hc-h11', 'en-u-hc-h24']).includes('cycle=4')"));
    CHECK(holds("date({dateStyle: 'full', timeStyle: 'short'}).includes('date=0/0/0 time=0:0:0') && date({dateStyle: 'full', timeStyle: 'short'}).endsWith('style=1,4')"));
    CHECK(holds("new Date(NaN).toLocaleString('x', null) === 'Invalid Date'"));
}

static void refuses_date_options(void)
{
    CHECK(holds("failure(() => date({timeZone: 'x/y'})) === 'RangeError: invalid time zone: x/y'"));
    CHECK(holds("failure(() => date({weekday: 'x'})) === 'RangeError: weekday must be \"narrow\", \"short\", or \"long\"'"));
    CHECK(holds("failure(() => date({fractionalSecondDigits: 4})) === 'RangeError: fractionalSecondDigits is out of range'"));
    CHECK(holds("failure(() => date({dateStyle: 'full', year: 'numeric'})) === 'TypeError: dateStyle and timeStyle may not be used with other DateTimeFormat options'"));
    CHECK(holds("failure(() => date({timeStyle: 'full'}, 'toLocaleDateString')) === 'TypeError: timeStyle is specified while formatting date is requested'"));
    CHECK(holds("failure(() => date({dateStyle: 'full'}, 'toLocaleTimeString')) === 'TypeError: dateStyle is specified while formatting time is requested'"));
    CHECK(holds("failure(() => date({calendar: 'gregorian'})) === 'RangeError: calendar is not a well-formed calendar value'"));
    CHECK(holds("date({timeZoneName: 'shortGeneric'}).includes('name=5') && date({timeZoneName: 'longGeneric'}).includes('name=6')"));
    CHECK(holds("failure(() => Date.prototype.toLocaleString.call({})).startsWith('TypeError')"));
    CHECK(holds("log(options => date(options)) === 'localeMatcher,calendar,numberingSystem,hour12,hourCycle,timeZone,weekday,era,year,month,day,dayPeriod,hour,minute,second,fractionalSecondDigits,timeZoneName,formatMatcher,dateStyle,timeStyle'"));
}

static void asks_for_the_locale(void)
{
    CHECK(holds("globalThis.asks = f => { globalThis.asked = 'nothing'; f(); return asked; }; true"));
    CHECK(holds("asks(() => (1).toLocaleString()) === 'nothing' && asks(() => (1).toLocaleString('en-US')) === 'nothing' && asks(() => (1).toLocaleString(['en-us', 'de'])) === 'nothing'"));
    CHECK(holds("asks(() => (1).toLocaleString('DE-de')) === 'de-de,|||1|0|0' && asks(() => (1).toLocaleString(['de', 'en-US'])) === 'de,en-us,|||1|0|0'"));
    CHECK(holds("asks(() => number({numberingSystem: 'thai'})) === '|thai||1|0|0' && asks(() => date({calendar: 'iso8601', numberingSystem: 'arab'})) === '|arab|iso8601|2|0|0'"));
    CHECK(holds("asks(() => date({hour12: true}, 'toLocaleString', 'fr')) === 'fr,|||2|2|1' && asks(() => date({hourCycle: 'h11'}, 'toLocaleString', 'fr')) === 'fr,|||2|1|0'"));
    CHECK(holds("failure(() => (1).toLocaleString('xx')) === 'TypeError: failed to format with this locale' && failure(() => date({}, 'toLocaleString', 'xx')).startsWith('TypeError')"));
}

static void maps_the_case_of_some_languages(void)
{
    CHECK(holds("'ab'.toLocaleUpperCase() === 'AB' && 'AB'.toLocaleLowerCase('en') === 'ab' && 'ab'.toLocaleUpperCase(['xx', 'tr']) === 'AB'"));
    CHECK(holds("'xy'.toLocaleUpperCase('tr').length === 40 && 'xy'.toLocaleUpperCase('TR-cy')[0] === 'B' && 'xy'.toLocaleUpperCase('tr')[21] === 'y'"));
    CHECK(holds("'x'.toLocaleLowerCase('az-Latn')[0] === 'b' && 'x'.toLocaleLowerCase('lit')[0] === 'c' && 'x'.toLocaleUpperCase(['el', 'en'])[0] === 'D'"));
    CHECK(holds("'X'.toLocaleLowerCase('el') === 'x' && ''.toLocaleUpperCase('tr') === ''"));
    CHECK(holds("'\\u{1d400}'.toLocaleUpperCase('lt').charCodeAt(1) === 0xd835"));
    CHECK(holds("failure(() => 'a'.toLocaleUpperCase([5])) === 'TypeError: locale value must be a string or object'"));
    CHECK(holds("failure(() => String.prototype.toLocaleUpperCase.call(null)).startsWith('TypeError') && String.prototype.toLocaleUpperCase.call(12) === '12'"));
}

static void names_the_time_zone(void)
{
    CHECK(holds("new Date(0).toString().endsWith(' (Türkiye Standard Time)') && new Date(0).toTimeString().endsWith(' (Türkiye Standard Time)')"));
    CHECK(holds("new Date(-1).toString().endsWith(' (Before)') && Date().endsWith(' (Türkiye Standard Time)')"));
    CHECK(holds("String(new Date(NaN)) === 'Invalid Date' && !new Date(0).toDateString().includes('(') && !new Date(0).toUTCString().includes('(')"));
    CHECK(holds("[0, -1000, 1e12, 253402300000000].every(ms => Date.parse(new Date(ms).toString()) === ms && new Date(new Date(ms).toString()).getTime() === ms)"));
}

static void arrays_pass_the_arguments_on(void)
{
    CHECK(holds("var item = { toLocaleString(...given) { return given.length + JSON.stringify(given); } }; [item].toLocaleString() === '2[null,null]'"));
    CHECK(holds("[item].toLocaleString('de', 5) === '2[\"de\",5]' && [item, item].toLocaleString('a').split('],').length === 2"));
    CHECK(holds("[5n, 1].toLocaleString('en', {style: 'percent'}).split('style=1').length === 3"));
    CHECK(holds("new Float64Array([1.5]).toLocaleString('en', {style: 'percent'}).startsWith('1.5 style=1')"));
}

RUN_TESTS(
    { "replaces the functions", replaces_the_functions },
    { "takes the offset of the host", takes_the_offset_of_the_host },
    { "resolves number options", resolves_number_options },
    { "refuses number options", refuses_number_options },
    { "resolves date options", resolves_date_options },
    { "refuses date options", refuses_date_options },
    { "asks for the locale", asks_for_the_locale },
    { "maps the case of some languages", maps_the_case_of_some_languages },
    { "names the time zone", names_the_time_zone },
    { "arrays pass the arguments on", arrays_pass_the_arguments_on })
