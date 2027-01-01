/// The functions of ECMA-402 that stand on JavaScript's own prototypes: `toLocale…String` of numbers, `BigInt`s and
/// dates, `toLocaleUpperCase` and `toLocaleLowerCase`, and the name of the time zone in `Date.prototype.toString`. This
/// file reads the arguments, `src/intl` makes the texts.
///
/// English is made by `src/intl`, every other language by `src/icu`. `en-US` stands in for one that ICU does not have.

#include "intl_options.h"

/// What `bun_intl::number::NumberOptions` is, field by field.
typedef struct IntlFormatNumber {
    uint8_t style;
    uint8_t currency_display;
    uint8_t accounting;
    uint8_t notation;
    uint8_t compact_long;
    uint8_t grouping;
    uint8_t sign_display;
    uint8_t rounding_mode;
    uint8_t digits;
    uint8_t strip_if_integer;
    uint8_t minimum_integer;
    uint8_t minimum_fraction;
    uint8_t maximum_fraction;
    uint8_t minimum_significant;
    uint8_t maximum_significant;
    uint8_t currency[3];
    uint16_t rounding_increment;
    uint8_t unit_display;
    uint8_t unit;
    uint8_t per_unit;
    uint32_t locale;
} IntlFormatNumber;

enum { INTL_FORMAT_STYLE_DECIMAL, INTL_FORMAT_STYLE_PERCENT, INTL_FORMAT_STYLE_CURRENCY, INTL_FORMAT_STYLE_UNIT };
enum { INTL_FORMAT_NOTATION_STANDARD, INTL_FORMAT_NOTATION_SCIENTIFIC, INTL_FORMAT_NOTATION_ENGINEERING, INTL_FORMAT_NOTATION_COMPACT };
enum { INTL_FORMAT_GROUPING_NEVER, INTL_FORMAT_GROUPING_AUTO, INTL_FORMAT_GROUPING_ALWAYS, INTL_FORMAT_GROUPING_MIN2 };
enum { INTL_FORMAT_DIGITS_FRACTION, INTL_FORMAT_DIGITS_SIGNIFICANT, INTL_FORMAT_DIGITS_MORE_PRECISION, INTL_FORMAT_DIGITS_LESS_PRECISION };

/// What `bun_intl::date::DateOptions` is, field by field.
typedef struct IntlFormatDate {
    uint8_t era;
    uint8_t weekday;
    uint8_t year;
    uint8_t month;
    uint8_t day;
    uint8_t hour;
    uint8_t minute;
    uint8_t second;
    uint8_t day_period;
    uint8_t fraction_digits;
    uint8_t zone_name;
    uint8_t hour_cycle;
    uint8_t date_style;
    uint8_t time_style;
    uint8_t hour12;
    uint32_t locale;
} IntlFormatDate;

enum { INTL_FORMAT_H11 = 1, INTL_FORMAT_H12, INTL_FORMAT_H23, INTL_FORMAT_H24 };

/// A value of `hour12`: the hour cycle replaces the letters of the pattern that the language has.
enum { INTL_FORMAT_HOUR12_OVER_LOCALE = 2 };

/// A value of `era`: one `G` is asked of the pattern generator, which leaves the width that the pattern of the language has.
enum { INTL_FORMAT_ERA_OF_PATTERN = 4 };

/// Which fields `toLocaleString`, `toLocaleDateString` and `toLocaleTimeString` need, and which they add.
typedef enum { INTL_FORMAT_ANY = 3, INTL_FORMAT_DATE = 1, INTL_FORMAT_TIME = 2 } IntlFormatParts;

size_t Bun__intlFormatNumber(const IntlFormatNumber *options, const uint8_t *text, size_t length, bool is_double, uint8_t *out, size_t capacity);
uint8_t Bun__intlCurrencyDigits(const uint8_t *code);
int64_t Bun__intlZone(const uint8_t *name, size_t length);
int64_t Bun__intlZoneOfProcess(void);
size_t Bun__intlFormatDate(const IntlFormatDate *options, double ms, int64_t zone, uint8_t *out, size_t capacity);
size_t Bun__intlDateZoneName(double ms, uint8_t *out, size_t capacity);
int32_t Bun__mapCaseUTF16(uint32_t language, bool to_upper, const uint16_t *text, int32_t length, uint16_t *out, int32_t capacity);

static const char *const intl_format_matchers[] = { "lookup", "best fit" };

/// The units that ECMA-402 has, each of them also as a part of `…-per-…`.
static const char intl_format_units[] =
    " acre bit byte celsius centimeter day degree fahrenheit fluid-ounce foot gallon gigabit gigabyte gram hectare hour"
    " inch kilobit kilobyte kilogram kilometer liter megabit megabyte meter microsecond mile mile-scandinavian milliliter"
    " millimeter millisecond minute month nanosecond ounce percent petabyte pound second stone terabit terabyte week yard"
    " year ";

static bool intl_format_listed(const char *list, const char *word, size_t length)
{
    for (const char *found = list; (found = strchr(found, ' ')) && found[1];) {
        found++;
        const char *end = strchr(found, ' ');
        if (end && (size_t)(end - found) == length && !memcmp(found, word, length))
            return true;
    }
    return false;
}

/// The locales that a call asks for, and after `intl_format_resolve` the one that it gets.
typedef struct IntlFormatLocale {
    IntlOptionsTags list;
    bool has_hour12;
    /// 1 to 4 for `h11` to `h24`, or 0.
    uint8_t hour_cycle;
    /// The number of `src/icu/lokma/locale.rs`.
    uint32_t id;
} IntlFormatLocale;

/// Which keywords of a locale count.
typedef enum { INTL_FORMAT_KEYWORDS_NONE, INTL_FORMAT_KEYWORDS_NUMBERS, INTL_FORMAT_KEYWORDS_DATES } IntlFormatKeywords;

/// What `LocaleRequest` in `src/jsc/intl_format.rs` is, field by field.
typedef struct IntlFormatRequest {
    const uint8_t *tags;
    size_t length;
    const char *numbering;
    const char *calendar;
    uint8_t keywords;
    uint8_t hour_cycle;
    bool has_hour12;
} IntlFormatRequest;

uint32_t Bun__intlResolveLocale(const IntlFormatRequest *request, uint8_t *hour_cycle);

/// Throws that ICU could not do what it was asked for.
static JSValue intl_format_failed(JSContext *ctx)
{
    if (intl_options_throw_left_out(ctx))
        return JS_EXCEPTION;
    return JS_ThrowTypeError(ctx, "failed to format with this locale");
}

/// `ResolveLocale` with the options `numberingSystem` and `calendar`, which are empty if they are not there.
static bool intl_format_resolve(JSContext *ctx, IntlFormatLocale *locale, IntlFormatKeywords keywords, const char *numbering, const char *calendar)
{
    if (dbuf_error(&locale->list.tags)) {
        JS_ThrowOutOfMemory(ctx);
        return false;
    }
    if (!locale->list.tags.size && !*numbering && !*calendar && intl_options_has_english_default())
        return true;
    IntlFormatRequest request = {
        .tags = locale->list.tags.buf,
        .length = locale->list.tags.size,
        .numbering = numbering,
        .calendar = calendar,
        .keywords = keywords,
        .hour_cycle = locale->hour_cycle,
        .has_hour12 = locale->has_hour12,
    };
    locale->id = Bun__intlResolveLocale(&request, &locale->hour_cycle);
    if (locale->id != UINT32_MAX)
        return true;
    intl_format_failed(ctx);
    return false;
}

/// The option `name` as a type of a keyword, into `out`. Empty if there is none or one too long to be known. False with
/// an exception.
static bool intl_format_type_option(JSContext *ctx, JSValueConst options, const char *name, const char *message, char out[24])
{
    const char *text;
    size_t length;
    out[0] = 0;
    int found = intl_options_text(ctx, options, name, &text, &length);
    if (found <= 0)
        return !found;
    bool is_type = length > 0 && intl_options_is_type(text, length);
    if (!is_type)
        JS_ThrowRangeError(ctx, "%s", message);
    else if (length < 24)
        strcpy(out, text);
    JS_FreeCString(ctx, text);
    return is_type;
}

/// `GetNumberOption` on a value that was read. -1 with an exception, `fallback` for `undefined`.
static int intl_format_digit_value(JSContext *ctx, JSValueConst value, const char *name, int minimum, int maximum, int fallback)
{
    if (JS_IsUndefined(value))
        return fallback;
    double number;
    if (JS_ToFloat64(ctx, &number, value))
        return -1;
    if (!(number >= minimum && number <= maximum)) {
        JS_ThrowRangeError(ctx, "%s is out of range", name);
        return -1;
    }
    return (int)floor(number);
}

static int intl_format_number_option(JSContext *ctx, JSValueConst options, const char *name, int minimum, int maximum, int fallback)
{
    JSValue value = JS_GetPropertyStr(ctx, options, name);
    if (JS_IsException(value))
        return -1;
    int number = intl_format_digit_value(ctx, value, name, minimum, maximum, fallback);
    JS_FreeValue(ctx, value);
    return number;
}

/// The position in `values`, `fallback` if there is no option, -2 with an exception.
static int intl_format_choice(JSContext *ctx, JSValueConst options, const char *name, const char *const *values, int count, const char *message, int fallback)
{
    int choice = intl_options_choice(ctx, options, name, values, count, message);
    return choice == -1 ? fallback : choice;
}

/// `useGrouping`: a boolean or one of three texts. -1 is "not said", -2 an exception.
static int intl_format_grouping(JSContext *ctx, JSValueConst options)
{
    JSValue value = JS_GetPropertyStr(ctx, options, "useGrouping");
    if (JS_IsException(value))
        return -2;
    int grouping = -2;
    if (JS_IsUndefined(value))
        grouping = -1;
    else if (JS_IsBool(value) && JS_VALUE_GET_BOOL(value))
        grouping = INTL_FORMAT_GROUPING_ALWAYS;
    else if (!JS_ToBool(ctx, value))
        grouping = INTL_FORMAT_GROUPING_NEVER;
    else {
        size_t length;
        const char *text = intl_options_to_utf8(ctx, value, &length);
        if (text) {
            static const char *const texts[] = { "min2", "auto", "always", "true", "false" };
            static const int groupings[] = { INTL_FORMAT_GROUPING_MIN2, INTL_FORMAT_GROUPING_AUTO, INTL_FORMAT_GROUPING_ALWAYS, -1, -1 };
            for (int i = 0; i < (int)countof(texts); i++)
                if (length == strlen(texts[i]) && !memcmp(text, texts[i], length))
                    grouping = groupings[i];
            if (grouping == -2)
                JS_ThrowRangeError(ctx, "useGrouping must be either true, false, \"min2\", \"auto\", or \"always\"");
            JS_FreeCString(ctx, text);
        }
    }
    JS_FreeValue(ctx, value);
    return grouping;
}

/// One more than the position of a unit in `intl_format_units`, 0 if it is not there.
static int intl_format_unit(const char *name, size_t length)
{
    int place = 0;
    for (const char *found = intl_format_units; (found = strchr(found, ' ')) && found[1];) {
        found++;
        place++;
        const char *end = strchr(found, ' ');
        if (end && (size_t)(end - found) == length && !memcmp(found, name, length))
            return place;
    }
    return 0;
}

/// Writes the name of the unit at a position that `intl_format_unit` gave, and returns its length.
static int intl_format_unit_name(int place, char *out, size_t capacity)
{
    const char *start = intl_format_units + 1;
    for (int i = 1; i < place; i++)
        start = strchr(start, ' ') + 1;
    return snprintf(out, capacity, "%.*s", (int)strcspn(start, " "), start);
}

/// Reads a unit identifier: one unit, or two with `-per-` between them.
static bool intl_format_read_unit(const char *unit, size_t length, IntlFormatNumber *out)
{
    const char *per = strstr(unit, "-per-");
    out->unit = intl_format_unit(unit, per ? (size_t)(per - unit) : length);
    out->per_unit = per ? intl_format_unit(per + 5, length - (per - unit) - 5) : 0;
    return out->unit && (!per || out->per_unit);
}

/// `SetNumberFormatUnitOptions`. `*style` is one of `INTL_FORMAT_STYLE_*`.
static bool intl_format_unit_options(JSContext *ctx, JSValueConst options, IntlFormatNumber *out, int *style)
{
    static const char *const styles[] = { "decimal", "percent", "currency", "unit" };
    static const char *const displays[] = { "code", "symbol", "narrowSymbol", "name" };
    static const uint8_t display_of[] = { 2, 0, 1, 3 };
    static const char *const signs[] = { "standard", "accounting" };
    static const char *const unit_displays[] = { "short", "narrow", "long" };

    *style = intl_format_choice(ctx, options, "style", styles, countof(styles), "style must be either \"decimal\", \"percent\", \"currency\", or \"unit\"", 0);
    if (*style < 0)
        return false;

    const char *text;
    size_t length;
    int found = intl_options_text(ctx, options, "currency", &text, &length);
    if (found < 0)
        return false;
    if (found) {
        bool is_code = length == 3;
        for (size_t i = 0; is_code && i < 3; i++) {
            is_code = (text[i] | 0x20) >= 'a' && (text[i] | 0x20) <= 'z';
            out->currency[i] = text[i] & ~0x20;
        }
        JS_FreeCString(ctx, text);
        if (!is_code) {
            JS_ThrowRangeError(ctx, "currency is not a well-formed currency code");
            return false;
        }
    } else if (*style == INTL_FORMAT_STYLE_CURRENCY) {
        JS_ThrowTypeError(ctx, "currency must be a string");
        return false;
    }

    int display = intl_format_choice(ctx, options, "currencyDisplay", displays, countof(displays), "currencyDisplay must be either \"code\", \"symbol\", or \"name\"", 1);
    if (display < 0)
        return false;
    out->currency_display = display_of[display];
    int sign = intl_format_choice(ctx, options, "currencySign", signs, countof(signs), "currencySign must be either \"standard\" or \"accounting\"", 0);
    if (sign < 0)
        return false;
    out->accounting = sign;

    found = intl_options_text(ctx, options, "unit", &text, &length);
    if (found < 0)
        return false;
    if (found) {
        bool is_unit = strlen(text) == length && intl_format_read_unit(text, length, out);
        JS_FreeCString(ctx, text);
        if (!is_unit) {
            JS_ThrowRangeError(ctx, "unit is not a well-formed unit identifier");
            return false;
        }
    } else if (*style == INTL_FORMAT_STYLE_UNIT) {
        JS_ThrowTypeError(ctx, "unit must be a string");
        return false;
    }
    int unit_display = intl_format_choice(ctx, options, "unitDisplay", unit_displays, countof(unit_displays), "unitDisplay must be either \"short\", \"narrow\", or \"long\"", 0);
    if (unit_display < 0)
        return false;
    out->unit_display = unit_display;
    if (*style != INTL_FORMAT_STYLE_UNIT)
        out->unit = out->per_unit = out->unit_display = 0;
    return true;
}

/// `SetNumberFormatDigitOptions`. `fraction` has the digits that the style gives without options.
static bool intl_format_digit_options(JSContext *ctx, JSValueConst options, IntlFormatNumber *out, int minimum_default, int maximum_default)
{
    static const char *const names[] = { "minimumFractionDigits", "maximumFractionDigits", "minimumSignificantDigits", "maximumSignificantDigits" };
    static const char *const modes[] = { "ceil", "floor", "expand", "trunc", "halfCeil", "halfFloor", "halfExpand", "halfTrunc", "halfEven" };
    static const char *const priorities[] = { "auto", "morePrecision", "lessPrecision" };
    static const char *const zeros[] = { "auto", "stripIfInteger" };
    static const int increments[] = { 1, 2, 5, 10, 20, 25, 50, 100, 200, 250, 500, 1000, 2000, 2500, 5000 };

    JSValue raw[4] = { JS_UNDEFINED, JS_UNDEFINED, JS_UNDEFINED, JS_UNDEFINED };
    bool is_done = false;
    do {
        int integer = intl_format_number_option(ctx, options, "minimumIntegerDigits", 1, 21, 1);
        if (integer < 0)
            break;
        out->minimum_integer = integer;
        int read = 0;
        while (read < 4 && !JS_IsException(raw[read] = JS_GetPropertyStr(ctx, options, names[read])))
            read++;
        if (read < 4)
            break;
        int increment = intl_format_number_option(ctx, options, "roundingIncrement", 1, 5000, 1);
        if (increment < 0)
            break;
        bool is_increment = false;
        for (size_t i = 0; i < countof(increments); i++)
            is_increment |= increments[i] == increment;
        if (!is_increment) {
            JS_ThrowRangeError(ctx, "roundingIncrement must be one of 1, 2, 5, 10, 20, 25, 50, 100, 200, 250, 500, 1000, 2000, 2500, 5000");
            break;
        }
        out->rounding_increment = increment;
        int mode = intl_format_choice(ctx, options, "roundingMode", modes, countof(modes),
            "roundingMode must be either \"ceil\", \"floor\", \"expand\", \"trunc\", \"halfCeil\", \"halfFloor\", \"halfExpand\", \"halfTrunc\", or \"halfEven\"", 6);
        if (mode < 0)
            break;
        out->rounding_mode = mode;
        int priority = intl_format_choice(ctx, options, "roundingPriority", priorities, countof(priorities),
            "roundingPriority must be either \"auto\", \"morePrecision\", or \"lessPrecision\"", 0);
        if (priority < 0)
            break;
        int strip = intl_format_choice(ctx, options, "trailingZeroDisplay", zeros, countof(zeros),
            "trailingZeroDisplay must be either \"auto\" or \"stripIfInteger\"", 0);
        if (strip < 0)
            break;
        out->strip_if_integer = strip;

        if (increment != 1)
            maximum_default = minimum_default;
        bool has_significant = !JS_IsUndefined(raw[2]) || !JS_IsUndefined(raw[3]);
        bool has_fraction = !JS_IsUndefined(raw[0]) || !JS_IsUndefined(raw[1]);
        bool is_compact = out->notation == INTL_FORMAT_NOTATION_COMPACT;
        bool needs_significant = priority || has_significant;
        bool needs_fraction = priority || !(has_significant || (!has_fraction && is_compact));

        if (needs_significant) {
            int minimum = intl_format_digit_value(ctx, raw[2], names[2], 1, 21, 1);
            if (minimum < 0)
                break;
            int maximum = intl_format_digit_value(ctx, raw[3], names[3], minimum, 21, 21);
            if (maximum < 0)
                break;
            out->minimum_significant = minimum;
            out->maximum_significant = maximum;
        }
        if (needs_fraction) {
            int minimum = minimum_default, maximum = maximum_default;
            if (has_fraction) {
                minimum = intl_format_digit_value(ctx, raw[0], names[0], 0, 100, 101);
                if (minimum < 0)
                    break;
                maximum = intl_format_digit_value(ctx, raw[1], names[1], 0, 100, 101);
                if (maximum < 0)
                    break;
                if (minimum > 100)
                    minimum = min_int(minimum_default, maximum);
                else if (maximum > 100)
                    maximum = max_int(maximum_default, minimum);
                else if (minimum > maximum) {
                    JS_ThrowRangeError(ctx, "Computed minimumFractionDigits is larger than maximumFractionDigits");
                    break;
                }
            }
            out->minimum_fraction = minimum;
            out->maximum_fraction = maximum;
        }

        if (!needs_significant && !needs_fraction) {
            out->minimum_fraction = 0;
            out->maximum_fraction = 0;
            out->minimum_significant = 1;
            out->maximum_significant = 2;
            out->digits = INTL_FORMAT_DIGITS_MORE_PRECISION;
        } else if (priority)
            out->digits = priority == 1 ? INTL_FORMAT_DIGITS_MORE_PRECISION : INTL_FORMAT_DIGITS_LESS_PRECISION;
        else
            out->digits = has_significant ? INTL_FORMAT_DIGITS_SIGNIFICANT : INTL_FORMAT_DIGITS_FRACTION;

        if (increment != 1) {
            if (out->digits != INTL_FORMAT_DIGITS_FRACTION) {
                JS_ThrowTypeError(ctx, "rounding type is not fraction-digits while roundingIncrement is specified");
                break;
            }
            if (out->minimum_fraction != out->maximum_fraction) {
                JS_ThrowRangeError(ctx, "maximumFractionDigits and minimumFractionDigits are different while roundingIncrement is specified");
                break;
            }
        }
        is_done = true;
    } while (0);
    for (int i = 0; i < 4; i++)
        JS_FreeValue(ctx, raw[i]);
    return is_done;
}

/// The options of `Intl.NumberFormat` that come after the locale, in the order of the standard.
static bool intl_format_number_fields(JSContext *ctx, JSValueConst options, IntlFormatLocale *locale, IntlFormatNumber *out)
{
    static const char *const notations[] = { "standard", "scientific", "engineering", "compact" };
    static const char *const compacts[] = { "short", "long" };
    static const char *const signs[] = { "auto", "never", "always", "exceptZero", "negative" };

    if (intl_options_choice(ctx, options, "localeMatcher", intl_format_matchers, countof(intl_format_matchers), "localeMatcher must be either \"lookup\" or \"best fit\"") == -2)
        return false;
    char numbering[24];
    if (!intl_format_type_option(ctx, options, "numberingSystem", "numberingSystem is not a well-formed numbering system value", numbering)
        || !intl_format_resolve(ctx, locale, INTL_FORMAT_KEYWORDS_NUMBERS, numbering, ""))
        return false;
    out->locale = locale->id;
    int style;
    if (!intl_format_unit_options(ctx, options, out, &style))
        return false;
    int notation = intl_format_choice(ctx, options, "notation", notations, countof(notations),
        "notation must be either \"standard\", \"scientific\", \"engineering\", or \"compact\"", 0);
    if (notation < 0)
        return false;
    out->style = style;
    out->notation = notation;

    int minimum_default = 0;
    int maximum_default = style == INTL_FORMAT_STYLE_PERCENT ? 0 : 3;
    if (style == INTL_FORMAT_STYLE_CURRENCY && notation == INTL_FORMAT_NOTATION_STANDARD)
        minimum_default = maximum_default = Bun__intlCurrencyDigits(out->currency);
    if (!intl_format_digit_options(ctx, options, out, minimum_default, maximum_default))
        return false;

    int compact = intl_format_choice(ctx, options, "compactDisplay", compacts, countof(compacts), "compactDisplay must be either \"short\" or \"long\"", 0);
    if (compact < 0)
        return false;
    out->compact_long = compact;
    int grouping = intl_format_grouping(ctx, options);
    if (grouping == -2)
        return false;
    out->grouping = grouping >= 0 ? grouping
        : notation == INTL_FORMAT_NOTATION_COMPACT ? INTL_FORMAT_GROUPING_MIN2
                                                   : INTL_FORMAT_GROUPING_AUTO;
    int sign = intl_format_choice(ctx, options, "signDisplay", signs, countof(signs),
        "signDisplay must be either \"auto\", \"never\", \"always\", \"exceptZero\", or \"negative\"", 0);
    if (sign < 0)
        return false;
    out->sign_display = sign;
    return true;
}

/// What `new Intl.NumberFormat(locales, options)` resolves.
static bool intl_format_read_number(JSContext *ctx, JSValueConst locales, JSValueConst options_value, IntlFormatNumber *out)
{
    IntlFormatLocale locale = { 0 };
    js_dbuf_init(ctx, &locale.list.tags);
    JSValue options = JS_EXCEPTION;
    if (intl_options_read_locales(ctx, locales, intl_options_keep_tag, &locale.list))
        options = JS_IsUndefined(options_value) ? JS_NewObjectProto(ctx, JS_NULL) : JS_ToObject(ctx, options_value);
    *out = (IntlFormatNumber){ 0 };
    bool is_read = !JS_IsException(options) && intl_format_number_fields(ctx, options, &locale, out);
    JS_FreeValue(ctx, options);
    dbuf_free(&locale.list.tags);
    return is_read;
}

/// The texts are UTF-8. `call` is made again with more room if the first one is too small, and gives `SIZE_MAX` if ICU could
/// not do it.
#define INTL_FORMAT_TEXT(result, call)                                     \
    do {                                                                   \
        uint8_t small[192];                                                \
        uint8_t *out = small;                                              \
        size_t capacity = sizeof(small);                                   \
        size_t needed = call;                                              \
        if (needed != SIZE_MAX && needed > capacity) {                     \
            out = js_malloc(ctx, needed);                                  \
            capacity = needed;                                             \
            if (out)                                                       \
                needed = call;                                             \
        }                                                                  \
        result = !out ? JS_EXCEPTION                                       \
            : needed == SIZE_MAX ? intl_format_failed(ctx)                 \
                                 : JS_NewStringLen(ctx, (char *)out, needed); \
        if (out != small)                                                  \
            js_free(ctx, out);                                             \
    } while (0)

/// Whether a value that is formatted as a number is a Number, and not a `BigInt` or a text.
static bool intl_format_is_double(JSValueConst value)
{
    int tag = JS_VALUE_GET_NORM_TAG(value);
    return tag == JS_TAG_INT || tag == JS_TAG_FLOAT64;
}

/// `ToString` of `value`, with `-0` for negative zero.
static const char *intl_format_digits(JSContext *ctx, JSValueConst value, size_t *length)
{
    double number;
    bool is_negative_zero = false;
    if (JS_VALUE_GET_NORM_TAG(value) == JS_TAG_FLOAT64) {
        number = JS_VALUE_GET_FLOAT64(value);
        is_negative_zero = number == 0 && signbit(number);
    }
    JSValue text = is_negative_zero ? js_new_string8(ctx, "-0") : JS_ToString(ctx, value);
    if (JS_IsException(text))
        return NULL;
    const char *digits = JS_ToCStringLen(ctx, length, text);
    JS_FreeValue(ctx, text);
    return digits;
}

/// The number in `value`, which is a Number, a `BigInt` or the text of a decimal literal.
static JSValue intl_format_number(JSContext *ctx, const IntlFormatNumber *options, JSValueConst value)
{
    size_t length;
    const char *digits = intl_format_digits(ctx, value, &length);
    if (!digits)
        return JS_EXCEPTION;
    JSValue result;
    INTL_FORMAT_TEXT(result, Bun__intlFormatNumber(options, (const uint8_t *)digits, length, intl_format_is_double(value), out, capacity));
    JS_FreeCString(ctx, digits);
    return result;
}

static JSValue intl_format_locale_number(JSContext *ctx, JSValue value, int argc, JSValueConst *argv)
{
    if (JS_IsException(value))
        return JS_EXCEPTION;
    IntlFormatNumber options;
    JSValue result = JS_EXCEPTION;
    if (intl_format_read_number(ctx, argc > 0 ? argv[0] : JS_UNDEFINED, argc > 1 ? argv[1] : JS_UNDEFINED, &options))
        result = intl_format_number(ctx, &options, value);
    JS_FreeValue(ctx, value);
    return result;
}

static JSValue intl_format_number_to_locale_string(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    return intl_format_locale_number(ctx, js_thisNumberValue(ctx, this_val), argc, argv);
}

static JSValue intl_format_bigint_to_locale_string(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    return intl_format_locale_number(ctx, js_thisBigIntValue(ctx, this_val), argc, argv);
}

/// The options of `Intl.DateTimeFormat` after the locale, in the order of the standard. `*zone` is the handle.
static bool intl_format_date_fields(JSContext *ctx, JSValueConst options, IntlFormatLocale *locale, IntlFormatDate *out, int64_t *zone,
    const char *own_zone)
{
    static const char *const hour_cycles[] = { "h11", "h12", "h23", "h24" };
    static const char *const texts[] = { "narrow", "short", "long" };
    static const char *const numbers[] = { "numeric", "2-digit" };
    static const char *const months[] = { "numeric", "2-digit", "narrow", "short", "long" };
    static const char *const zone_names[] = { "short", "long", "shortOffset", "longOffset", "shortGeneric", "longGeneric" };
    static const char *const format_matchers[] = { "basic", "best fit" };
    static const char *const styles[] = { "full", "long", "medium", "short" };

    if (intl_options_choice(ctx, options, "localeMatcher", intl_format_matchers, countof(intl_format_matchers), "localeMatcher must be either \"lookup\" or \"best fit\"") == -2)
        return false;
    char calendar[24], numbering[24];
    if (!intl_format_type_option(ctx, options, "calendar", "calendar is not a well-formed calendar value", calendar)
        || !intl_format_type_option(ctx, options, "numberingSystem", "numberingSystem is not a well-formed numbering system value", numbering))
        return false;
    int hour12 = intl_options_boolean(ctx, options, "hour12");
    if (hour12 == -2)
        return false;
    int hour_cycle = intl_options_choice(ctx, options, "hourCycle", hour_cycles, countof(hour_cycles), "hourCycle must be \"h11\", \"h12\", \"h23\", or \"h24\"");
    if (hour_cycle == -2)
        return false;
    locale->has_hour12 = hour12 >= 0;
    locale->hour_cycle = hour12 >= 0 ? (hour12 ? INTL_FORMAT_H12 : INTL_FORMAT_H23) : hour_cycle + 1;
    if (!intl_format_resolve(ctx, locale, INTL_FORMAT_KEYWORDS_DATES, numbering, calendar))
        return false;
    out->locale = locale->id;
    out->hour12 = locale->has_hour12;
    out->hour_cycle = locale->hour_cycle;

    const char *name;
    size_t length;
    int found = intl_options_text(ctx, options, "timeZone", &name, &length);
    if (found < 0)
        return false;
    if (own_zone) {
        if (found) {
            JS_FreeCString(ctx, name);
            JS_ThrowTypeError(ctx, "ZonedDateTime.toLocaleString does not accept a timeZone option; the ZonedDateTime's time zone is used");
            return false;
        }
        *zone = Bun__intlZone((const uint8_t *)own_zone, strlen(own_zone));
        if (*zone < 0) {
            JS_ThrowRangeError(ctx, "invalid time zone: %s", own_zone);
            return false;
        }
    } else if (found) {
        *zone = Bun__intlZone((const uint8_t *)name, length);
        if (*zone < 0)
            JS_ThrowRangeError(ctx, "invalid time zone: %s", name);
        JS_FreeCString(ctx, name);
        if (*zone < 0)
            return false;
    } else
        *zone = Bun__intlZoneOfProcess();

#define INTL_FORMAT_FIELD(field, property, values, message)                                \
    do {                                                                                   \
        int choice = intl_options_choice(ctx, options, property, values, countof(values), message); \
        if (choice == -2)                                                                  \
            return false;                                                                  \
        out->field = choice + 1;                                                           \
    } while (0)

    INTL_FORMAT_FIELD(weekday, "weekday", texts, "weekday must be \"narrow\", \"short\", or \"long\"");
    INTL_FORMAT_FIELD(era, "era", texts, "era must be \"narrow\", \"short\", or \"long\"");
    INTL_FORMAT_FIELD(year, "year", numbers, "year must be \"2-digit\" or \"numeric\"");
    INTL_FORMAT_FIELD(month, "month", months, "month must be \"2-digit\", \"numeric\", \"narrow\", \"short\", or \"long\"");
    INTL_FORMAT_FIELD(day, "day", numbers, "day must be \"2-digit\" or \"numeric\"");
    INTL_FORMAT_FIELD(day_period, "dayPeriod", texts, "dayPeriod must be \"narrow\", \"short\", or \"long\"");
    INTL_FORMAT_FIELD(hour, "hour", numbers, "hour must be \"2-digit\" or \"numeric\"");
    INTL_FORMAT_FIELD(minute, "minute", numbers, "minute must be \"2-digit\" or \"numeric\"");
    INTL_FORMAT_FIELD(second, "second", numbers, "second must be \"2-digit\" or \"numeric\"");
    int fraction = intl_format_number_option(ctx, options, "fractionalSecondDigits", 1, 3, 0);
    if (fraction < 0)
        return false;
    out->fraction_digits = fraction;
    INTL_FORMAT_FIELD(zone_name, "timeZoneName", zone_names,
        "timeZoneName must be \"short\", \"long\", \"shortOffset\", \"longOffset\", \"shortGeneric\", or \"longGeneric\"");
    if (intl_options_choice(ctx, options, "formatMatcher", format_matchers, countof(format_matchers), "formatMatcher must be either \"basic\" or \"best fit\"") == -2)
        return false;
    INTL_FORMAT_FIELD(date_style, "dateStyle", styles, "dateStyle must be \"full\", \"long\", \"medium\", or \"short\"");
    INTL_FORMAT_FIELD(time_style, "timeStyle", styles, "timeStyle must be \"full\", \"long\", \"medium\", or \"short\"");
#undef INTL_FORMAT_FIELD
    return true;
}

/// What only some callers of `intl_format_read_date` say or ask: the zone that a `ZonedDateTime` brings, and whether
/// the year, the month and the day were added.
typedef struct IntlFormatRead {
    const char *own_zone;
    bool is_defaulted;
} IntlFormatRead;

/// What `CreateDateTimeFormat` resolves. `required` says which fields a call needs, `defaults` which ones it adds if
/// there is none of them.
static bool intl_format_read_date(JSContext *ctx, JSValueConst locales, JSValueConst options_value, IntlFormatParts required,
    IntlFormatParts defaults, IntlFormatDate *out, int64_t *zone, IntlFormatRead *read)
{
    IntlFormatLocale locale = { 0 };
    js_dbuf_init(ctx, &locale.list.tags);
    JSValue options = JS_EXCEPTION;
    if (intl_options_read_locales(ctx, locales, intl_options_keep_tag, &locale.list))
        options = JS_IsUndefined(options_value) ? JS_NewObjectProto(ctx, JS_NULL) : JS_ToObject(ctx, options_value);
    *out = (IntlFormatDate){ 0 };
    bool is_read = !JS_IsException(options) && intl_format_date_fields(ctx, options, &locale, out, zone, read ? read->own_zone : NULL);
    JS_FreeValue(ctx, options);
    dbuf_free(&locale.list.tags);
    if (!is_read)
        return false;

    bool has_date = out->weekday || out->year || out->month || out->day;
    bool has_time = out->day_period || out->hour || out->minute || out->second || out->fraction_digits;
    if (out->date_style || out->time_style) {
        if (has_date || has_time || out->era || out->zone_name) {
            JS_ThrowTypeError(ctx, "dateStyle and timeStyle may not be used with other DateTimeFormat options");
            return false;
        }
        if (required == INTL_FORMAT_DATE && out->time_style) {
            JS_ThrowTypeError(ctx, "timeStyle is specified while formatting date is requested");
            return false;
        }
        if (required == INTL_FORMAT_TIME && out->date_style) {
            JS_ThrowTypeError(ctx, "dateStyle is specified while formatting time is requested");
            return false;
        }
        return true;
    }
    if ((required & INTL_FORMAT_DATE && has_date) || (required & INTL_FORMAT_TIME && has_time))
        return true;
    if (read)
        read->is_defaulted = defaults & INTL_FORMAT_DATE;
    if (defaults & INTL_FORMAT_DATE)
        out->year = out->month = out->day = 1;
    if (defaults & INTL_FORMAT_TIME)
        out->hour = out->minute = out->second = 1;
    return true;
}

static JSValue intl_format_date(JSContext *ctx, const IntlFormatDate *options, double ms, int64_t zone)
{
    JSValue result;
    INTL_FORMAT_TEXT(result, Bun__intlFormatDate(options, ms, zone, out, capacity));
    return result;
}

/// `magic` is the `IntlFormatParts` that the method needs.
static JSValue intl_format_date_to_locale_string(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int magic)
{
    double ms;
    if (JS_ThisTimeValue(ctx, &ms, this_val))
        return JS_EXCEPTION;
    if (isnan(ms))
        return js_new_string8(ctx, "Invalid Date");
    IntlFormatDate options;
    int64_t zone;
    if (!intl_format_read_date(ctx, argc > 0 ? argv[0] : JS_UNDEFINED, argc > 1 ? argv[1] : JS_UNDEFINED, magic, magic, &options, &zone, NULL))
        return JS_EXCEPTION;
    return intl_format_date(ctx, &options, ms, zone);
}

/// The languages whose letters do not change their case as the other ones do, with what `Bun__mapCaseUTF16` calls them.
typedef struct IntlFormatCase {
    bool is_first_seen;
    uint32_t language;
} IntlFormatCase;

enum { INTL_FORMAT_CASE_ROOT, INTL_FORMAT_CASE_TURKIC, INTL_FORMAT_CASE_LITHUANIAN, INTL_FORMAT_CASE_GREEK };

/// Only the first locale of the list counts.
static void intl_format_case_tag(void *opaque, const IntlOptionsTag *tag)
{
    IntlFormatCase *chosen = opaque;
    if (chosen->is_first_seen)
        return;
    chosen->is_first_seen = true;
    if (!strcmp(tag->language, "tr") || !strcmp(tag->language, "az"))
        chosen->language = INTL_FORMAT_CASE_TURKIC;
    else if (!strcmp(tag->language, "lt"))
        chosen->language = INTL_FORMAT_CASE_LITHUANIAN;
    else if (!strcmp(tag->language, "el"))
        chosen->language = INTL_FORMAT_CASE_GREEK;
}

static JSValue intl_format_map_case(JSContext *ctx, JSString *text, uint32_t language, bool to_upper)
{
    uint16_t *units = js_malloc(ctx, max_int(1, js_text_length(text)) * sizeof(*units));
    if (!units)
        return JS_EXCEPTION;
    for (uint32_t i = 0; i < js_text_length(text); i++)
        units[i] = string_get(text, i);
    int32_t capacity = js_text_length(text) + 16;
    uint16_t *out = js_malloc(ctx, capacity * sizeof(*out));
    int32_t needed = out ? Bun__mapCaseUTF16(language, to_upper, units, js_text_length(text), out, capacity) : 0;
    if (out && needed > capacity) {
        js_free(ctx, out);
        capacity = needed;
        out = js_malloc(ctx, capacity * sizeof(*out));
        if (out)
            needed = Bun__mapCaseUTF16(language, to_upper, units, js_text_length(text), out, capacity);
    }
    JSValue result = !out ? JS_EXCEPTION
        : needed < 0      ? JS_ThrowOutOfMemory(ctx)
                          : JS_NewStringUTF16(ctx, out, needed);
    js_free(ctx, units);
    js_free(ctx, out);
    return result;
}

/// `is_upper` is 1 for `toLocaleUpperCase`.
static JSValue intl_format_to_locale_case(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int is_upper)
{
    JSValue text = JS_ToStringCheckObject(ctx, this_val);
    if (JS_IsException(text))
        return text;
    IntlFormatCase chosen = { 0 };
    JSValue result = JS_EXCEPTION;
    if (intl_options_read_locales(ctx, argc > 0 ? argv[0] : JS_UNDEFINED, intl_format_case_tag, &chosen)) {
        bool is_special = chosen.language == INTL_FORMAT_CASE_GREEK ? is_upper : chosen.language != INTL_FORMAT_CASE_ROOT;
        result = is_special && js_text_length(JS_VALUE_GET_STRING(text))
            ? intl_format_map_case(ctx, JS_VALUE_GET_STRING(text), chosen.language, is_upper)
            : js_string_toLowerCase(ctx, text, 0, NULL, !is_upper);
    }
    JS_FreeValue(ctx, text);
    return result;
}

bool Bun__offsetFromZoneFiles(int64_t time, int32_t *seconds);

static bool intl_format_zone_offset(int64_t time, int *offset)
{
    int32_t seconds;
    if (!Bun__offsetFromZoneFiles(time, &seconds))
        return false;
    *offset = -seconds;
    return true;
}

/// Each of the two names has a function of its own, so that an error about the one that a cut left out names it.
static JSValue intl_format_to_locale_lower_case(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    return intl_format_to_locale_case(ctx, this_val, argc, argv, 0);
}

static JSValue intl_format_to_locale_upper_case(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv)
{
    return intl_format_to_locale_case(ctx, this_val, argc, argv, 1);
}

static size_t intl_format_zone_name(double ms, char *out, size_t capacity)
{
    size_t length = Bun__intlDateZoneName(ms, (uint8_t *)out, capacity);
    return length <= capacity ? length : 0;
}

static const JSCFunctionListEntry intl_format_number_functions[] = {
    JS_CFUNC_DEF("toLocaleString", 0, intl_format_number_to_locale_string),
};

static const JSCFunctionListEntry intl_format_bigint_functions[] = {
    JS_CFUNC_DEF("toLocaleString", 0, intl_format_bigint_to_locale_string),
};

static const JSCFunctionListEntry intl_format_date_functions[] = {
    JS_CFUNC_MAGIC_DEF("toLocaleString", 0, intl_format_date_to_locale_string, INTL_FORMAT_ANY),
    JS_CFUNC_MAGIC_DEF("toLocaleDateString", 0, intl_format_date_to_locale_string, INTL_FORMAT_DATE),
    JS_CFUNC_MAGIC_DEF("toLocaleTimeString", 0, intl_format_date_to_locale_string, INTL_FORMAT_TIME),
};

static const JSCFunctionListEntry intl_format_string_functions[] = {
    JS_CFUNC_DEF("toLocaleLowerCase", 0, intl_format_to_locale_lower_case),
    JS_CFUNC_DEF("toLocaleUpperCase", 0, intl_format_to_locale_upper_case),
};

/// Puts these functions in the place of the engine's own, which a prototype has not made yet. False if one is not there.
static bool intl_format_replace(JSContext *ctx, JSClassID class_id, const JSCFunctionListEntry *entries, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        JSAtom name = JS_NewAtom(ctx, entries[i].name);
        if (name == JS_ATOM_NULL)
            return false;
        JSProperty *slot;
        JSShapeProperty *property = find_own_property(&slot, JS_VALUE_GET_OBJ(ctx->class_proto[class_id]), name);
        JS_FreeAtom(ctx, name);
        if (!property || (property->flags & JS_PROP_TMASK) != JS_PROP_AUTOINIT || js_autoinit_get_id(slot) != JS_AUTOINIT_ID_PROP)
            return false;
        const JSCFunctionListEntry *old = slot->u.init.opaque;
        if (old->def_type != JS_DEF_CFUNC || old == &entries[i])
            return false;
        slot->u.init.opaque = (void *)&entries[i];
    }
    return true;
}

/// For a realm that has not read these properties yet. False if it was called before.
bool intl_format_install(JSContext *ctx)
{
    JS_SetLocaleSupport(JS_GetRuntime(ctx), intl_format_zone_name);
    if (getenv("ICU_DATA") || getenv("ICU_TIMEZONE_FILES_DIR"))
        __atomic_store_n(&js_zone_offset_source, intl_format_zone_offset, __ATOMIC_RELAXED);
    return intl_format_replace(ctx, JS_CLASS_NUMBER, intl_format_number_functions, countof(intl_format_number_functions))
        && intl_format_replace(ctx, JS_CLASS_BIG_INT, intl_format_bigint_functions, countof(intl_format_bigint_functions))
        && intl_format_replace(ctx, JS_CLASS_DATE, intl_format_date_functions, countof(intl_format_date_functions))
        && intl_format_replace(ctx, JS_CLASS_STRING, intl_format_string_functions, countof(intl_format_string_functions));
}
