/// The global `Intl` of ECMA-402, made at its first access. `Collator`, `DateTimeFormat`, `NumberFormat`,
/// `getCanonicalLocales` and `supportedValuesOf` are here: they read the options as `toLocale…String` and `localeCompare`
/// do (`intl_format.c`, `collation.c`), and `src/intl` makes the texts. `src/js/internal/intl.ts` has the other classes.
///
/// The languages are those of `intl_options_languages`. `resolvedOptions` says `en-US` for every other one, and
/// `supportedLocalesOf` leaves it out.

#include "../builtins.h"
#include "intl_options.h"

typedef enum IntlObjectKind {
    INTL_OBJECT_COLLATOR,
    INTL_OBJECT_DATE_TIME_FORMAT,
    INTL_OBJECT_NUMBER_FORMAT,
    INTL_OBJECT_KINDS,
} IntlObjectKind;

/// What an instance is, after its options were read.
typedef struct IntlObject {
    char locale[48];
    union {
        IntlFormatNumber number;
        struct {
            IntlFormatDate options;
            int64_t zone;
        } date;
        uint32_t collation;
    };
} IntlObject;

_Static_assert(INTL_OBJECT_KINDS == INTL_OPTIONS_CONSTRUCTORS, "intl_options.h keeps a constructor of each kind");

size_t Bun__intlNumberParts(const IntlFormatNumber *options, const uint8_t *text, size_t length, uint8_t *out, size_t capacity);
size_t Bun__intlDateParts(const IntlFormatDate *options, double ms, int64_t zone, uint8_t *out, size_t capacity);
void Bun__intlResolvedDate(const IntlFormatDate *options, IntlFormatDate *out);
size_t Bun__intlZoneName(int64_t zone, uint8_t *out, size_t capacity);
size_t Bun__intlSupported(bool currencies, uint8_t *out, size_t capacity);
size_t Bun__intlDisplayName(uint8_t language, const uint8_t *key, size_t length, uint8_t *out, size_t capacity);

size_t Bun__intlNumberRange(const IntlFormatNumber *options, const uint8_t *start, size_t start_length, const uint8_t *end, size_t end_length, bool is_parts, uint8_t *out, size_t capacity);
size_t Bun__intlDateRange(const IntlFormatDate *options, double start, double end, int64_t zone, bool is_parts, uint8_t *out, size_t capacity);

static const char *const intl_object_names[] = { "Collator", "DateTimeFormat", "NumberFormat" };

static const LkClass *intl_object_class(JSContext *ctx, IntlObjectKind kind)
{
    IntlOptionsRuntime *runtime = intl_options_runtime(JS_GetRuntime(ctx));
    if (!runtime->classes[kind])
        runtime->classes[kind] = lk_class_register(JS_GetRuntime(ctx), "Object", 1, free);
    return runtime->classes[kind];
}

static bool intl_object_add(JSContext *ctx, JSValueConst object, const char *name, JSValue value)
{
    return !JS_IsException(value) && JS_DefinePropertyValueStr(ctx, object, name, value, JS_PROP_C_W_E) >= 0;
}

static bool intl_object_add_text(JSContext *ctx, JSValueConst object, const char *name, const char *text)
{
    return intl_object_add(ctx, object, name, JS_NewString(ctx, text));
}

/// `text` is a list of entries with `separator` after each one.
static JSValue intl_object_split(JSContext *ctx, const char *text, size_t length, char separator)
{
    JSValue array = JS_NewArray(ctx);
    uint32_t index = 0;
    for (const char *entry = text, *end; !JS_IsException(array) && entry < text + length; entry = end + 1) {
        end = memchr(entry, separator, text + length - entry);
        if (!end)
            end = text + length;
        JSValue value = JS_NewStringLen(ctx, entry, end - entry);
        if (JS_IsException(value) || JS_DefinePropertyValueUint32(ctx, array, index++, value, JS_PROP_C_W_E) < 0) {
            JS_FreeValue(ctx, array);
            array = JS_EXCEPTION;
        }
    }
    return array;
}

/// The array of `formatToParts`, from the type and the text of every part, each followed by a NUL. The parts of a range
/// have their source after that.
static JSValue intl_object_parts(JSContext *ctx, JSValue list, bool has_source)
{
    size_t length;
    const char *text = JS_IsException(list) ? NULL : JS_ToCStringLen(ctx, &length, list);
    JS_FreeValue(ctx, list);
    if (!text)
        return JS_EXCEPTION;
    JSValue array = JS_NewArray(ctx);
    uint32_t index = 0;
    for (const char *type = text; !JS_IsException(array) && type < text + length;) {
        const char *value = type + strlen(type) + 1;
        JSValue part = JS_NewObject(ctx);
        const char *source = value + strlen(value) + 1;
        if (JS_IsException(part) || !intl_object_add_text(ctx, part, "type", type) || !intl_object_add_text(ctx, part, "value", value)
            || (has_source && !intl_object_add_text(ctx, part, "source", source))
            || JS_DefinePropertyValueUint32(ctx, array, index++, js_dup(part), JS_PROP_C_W_E) < 0) {
            JS_FreeValue(ctx, array);
            array = JS_EXCEPTION;
        }
        JS_FreeValue(ctx, part);
        type = has_source ? source + strlen(source) + 1 : source;
    }
    JS_FreeCString(ctx, text);
    return array;
}

/// Whether `text` is a `StrDecimalLiteral` that is not `Infinity`, without the white space around it.
static bool intl_object_is_decimal(const char *text, size_t length)
{
    const char *end = text + length;
    size_t digits = 0;
    if (text < end && (*text == '+' || *text == '-'))
        text++;
    for (; text < end && is_digit(*text); text++)
        digits++;
    if (text < end && *text == '.')
        for (text++; text < end && is_digit(*text); text++)
            digits++;
    if (!digits)
        return false;
    if (text < end && (*text == 'e' || *text == 'E')) {
        text++;
        if (text < end && (*text == '+' || *text == '-'))
            text++;
        size_t exponent = 0;
        for (; text < end && is_digit(*text); text++)
            exponent++;
        if (!exponent)
            return false;
    }
    return text == end;
}

/// `ToIntlMathematicalValue`: a Number, a `BigInt`, or the text of a decimal literal, which keeps all its digits. The
/// text of a literal with another base gives a `BigInt`.
static JSValue intl_object_mathematical_value(JSContext *ctx, JSValueConst value)
{
    JSValue primitive = JS_ToPrimitive(ctx, value, HINT_NUMBER);
    if (JS_IsException(primitive) || JS_IsBigInt(primitive))
        return primitive;
    double number;
    if (!JS_IsString(primitive)) {
        int failed = JS_ToFloat64(ctx, &number, primitive);
        JS_FreeValue(ctx, primitive);
        return failed ? JS_EXCEPTION : __JS_NewFloat64(number);
    }
    JSValue trimmed = js_string_trim(ctx, primitive, 0, NULL, 3);
    JS_FreeValue(ctx, primitive);
    if (JS_IsException(trimmed) || JS_ToFloat64(ctx, &number, trimmed)) {
        JS_FreeValue(ctx, trimmed);
        return JS_EXCEPTION;
    }
    size_t length;
    const char *text = JS_ToCStringLen(ctx, &length, trimmed);
    if (!text) {
        JS_FreeValue(ctx, trimmed);
        return JS_EXCEPTION;
    }
    JSValue result;
    if (number == 0 || isnan(number))
        result = __JS_NewFloat64(number);
    else if (length > 1 && text[0] == '0' && (text[1] | 0x20) >= 'b' && (text[1] | 0x20) != 'e')
        result = JS_StringToBigInt(ctx, js_dup(trimmed));
    else if (isfinite(number) && intl_object_is_decimal(text, length))
        result = JS_NewString(ctx, *text == '+' ? text + 1 : text);
    else
        result = __JS_NewFloat64(number);
    JS_FreeCString(ctx, text);
    JS_FreeValue(ctx, trimmed);
    return result;
}

/// The time value that `format` and `formatToParts` of a date format take. False with an exception.
static bool intl_object_time(JSContext *ctx, JSValueConst value, double *ms)
{
    if (JS_IsUndefined(value)) {
        *ms = date_now(ctx);
        return true;
    }
    if (JS_ToFloat64(ctx, ms, value))
        return false;
    if (!(fabs(*ms) <= 8.64e15)) {
        JS_ThrowRangeError(ctx, "date value is not finite in DateTimeFormat format()");
        return false;
    }
    *ms = trunc(*ms) + 0.0;
    return true;
}

/// What `format`, `compare` and `formatToParts` give. `compare` takes two arguments.
static JSValue intl_object_apply(JSContext *ctx, const IntlObject *object, IntlObjectKind kind, int argc, JSValueConst *argv, bool is_parts)
{
    JSValueConst first = argc > 0 ? argv[0] : JS_UNDEFINED;
    JSValue result = JS_EXCEPTION;
    if (kind == INTL_OBJECT_DATE_TIME_FORMAT) {
        double ms;
        if (!intl_object_time(ctx, first, &ms))
            return JS_EXCEPTION;
        if (!is_parts)
            return intl_format_date(ctx, &object->date.options, ms, object->date.zone);
        INTL_FORMAT_TEXT(result, Bun__intlDateParts(&object->date.options, ms, object->date.zone, out, capacity));
        return intl_object_parts(ctx, result, false);
    }
    if (kind == INTL_OBJECT_NUMBER_FORMAT) {
        JSValue value = intl_object_mathematical_value(ctx, first);
        if (JS_IsException(value))
            return value;
        if (!is_parts) {
            result = intl_format_number(ctx, &object->number, value);
        } else {
            size_t length;
            const char *digits = intl_format_digits(ctx, value, &length);
            if (digits) {
                INTL_FORMAT_TEXT(result, Bun__intlNumberParts(&object->number, (const uint8_t *)digits, length, out, capacity));
                JS_FreeCString(ctx, digits);
                result = intl_object_parts(ctx, result, false);
            }
        }
        JS_FreeValue(ctx, value);
        return result;
    }
    JSValue a = JS_ToString(ctx, first);
    if (JS_IsException(a))
        return a;
    JSValue b = JS_ToString(ctx, argc > 1 ? argv[1] : JS_UNDEFINED);
    if (!JS_IsException(b))
        result = collation_compare(ctx, object->collation, JS_VALUE_GET_STRING(a), JS_VALUE_GET_STRING(b));
    JS_FreeValue(ctx, a);
    JS_FreeValue(ctx, b);
    return result;
}

/// The function that the getter `format` or `compare` gives. `data` is the instance.
static JSValue intl_object_bound(JSContext *ctx, JSValueConst this_val, int argc, JSValueConst *argv, int magic, JSValue *data)
{
    LkInstance *instance = lk_instance_of(data[0], intl_object_class(ctx, magic));
    return intl_object_apply(ctx, instance->native, magic, argc, argv, false);
}

/// The instance that a method is called on, with a reference in `*wrapper` that the caller frees. A method of a format
/// also takes the object that holds one since it was made without `new`. NULL with an exception.
static LkInstance *intl_object_this(JSContext *ctx, LkCallFrame *frame, IntlObjectKind kind, const char *method, JSValue *wrapper)
{
    const LkClass *class_info = intl_object_class(ctx, kind);
    JSValue this_val = lk_decode(frame->this_value);
    LkInstance *instance = lk_instance_of(this_val, class_info);
    *wrapper = js_dup(this_val);
    if (!instance && kind != INTL_OBJECT_COLLATOR && JS_IsObject(this_val)) {
        IntlOptionsRealm *realm = intl_options_realm(ctx);
        int is_instance = realm->is_made ? JS_OrdinaryIsInstanceOf(ctx, this_val, realm->constructors[kind]) : 0;
        if (is_instance) {
            JSAtom fallback = is_instance > 0 ? JS_ValueToAtom(ctx, realm->fallback) : JS_ATOM_NULL;
            JS_FreeValue(ctx, *wrapper);
            *wrapper = fallback == JS_ATOM_NULL ? JS_EXCEPTION : JS_GetProperty(ctx, this_val, fallback);
            JS_FreeAtom(ctx, fallback);
            if (JS_IsException(*wrapper))
                return NULL;
            instance = lk_instance_of(*wrapper, class_info);
        }
    }
    if (!instance) {
        JS_FreeValue(ctx, *wrapper);
        JS_ThrowTypeError(ctx, "Intl.%s.prototype.%s called on value that's not a %s", intl_object_names[kind], method,
            intl_object_names[kind]);
    }
    return instance;
}

static LkValue intl_object_give(JSContext *ctx, JSValue value)
{
    return JS_IsException(value) ? LK_EMPTY : lk_own(ctx, value);
}

static LkValue intl_object_bound_getter(JSContext *ctx, LkCallFrame *frame, IntlObjectKind kind)
{
    bool is_compare = kind == INTL_OBJECT_COLLATOR;
    JSValue wrapper;
    LkInstance *instance = intl_object_this(ctx, frame, kind, is_compare ? "compare" : "format", &wrapper);
    if (!instance)
        return LK_EMPTY;
    if (JS_IsUndefined(instance->slots[0])) {
        JSValue bound = JS_NewCFunctionData(ctx, intl_object_bound, is_compare ? 2 : 1, kind, 1, vc(&wrapper));
        if (JS_IsException(bound)) {
            JS_FreeValue(ctx, wrapper);
            return LK_EMPTY;
        }
        lk_instance_set_slot(lk_runtime(ctx), instance, 0, bound);
    }
    JSValue result = js_dup(instance->slots[0]);
    JS_FreeValue(ctx, wrapper);
    return intl_object_give(ctx, result);
}

static LkValue intl_object_format_to_parts(JSContext *ctx, LkCallFrame *frame, IntlObjectKind kind)
{
    JSValue wrapper = js_dup(lk_decode(frame->this_value));
    LkInstance *instance = lk_instance_of(wrapper, intl_object_class(ctx, kind));
    if (!instance) {
        JS_FreeValue(ctx, wrapper);
        JS_ThrowTypeError(ctx, "Intl.%s.prototype.formatToParts called on value that's not a %s", intl_object_names[kind],
            intl_object_names[kind]);
        return LK_EMPTY;
    }
    JSValue argument = frame->argc > 0 ? lk_decode(frame->argv[0]) : JS_UNDEFINED;
    JSValue result = intl_object_apply(ctx, instance->native, kind, 1, vc(&argument), true);
    JS_FreeValue(ctx, wrapper);
    return intl_object_give(ctx, result);
}

/// `formatRange` of a number format, or `formatRangeToParts`.
static JSValue intl_object_number_range(JSContext *ctx, const IntlFormatNumber *options, JSValueConst start, JSValueConst end, bool is_parts)
{
    JSValue values[2] = { intl_object_mathematical_value(ctx, start), JS_UNDEFINED };
    if (!JS_IsException(values[0]))
        values[1] = intl_object_mathematical_value(ctx, end);
    JSValue result = JS_EXCEPTION;
    const char *digits[2] = { 0 };
    size_t lengths[2];
    if (!JS_IsException(values[0]) && !JS_IsException(values[1])) {
        digits[0] = intl_format_digits(ctx, values[0], &lengths[0]);
        if (digits[0])
            digits[1] = intl_format_digits(ctx, values[1], &lengths[1]);
    }
    if (digits[1]) {
        if (!strcmp(digits[0], "NaN") || !strcmp(digits[1], "NaN"))
            JS_ThrowRangeError(ctx, "Passed numbers are out of range");
        else
            INTL_FORMAT_TEXT(result, Bun__intlNumberRange(options, (const uint8_t *)digits[0], lengths[0], (const uint8_t *)digits[1], lengths[1], is_parts, out, capacity));
    }
    for (int i = 0; i < 2; i++) {
        JS_FreeCString(ctx, digits[i]);
        JS_FreeValue(ctx, values[i]);
    }
    return result;
}

/// `formatRange` of a date format, or `formatRangeToParts`. Both arguments are converted before either is checked.
static JSValue intl_object_date_range(JSContext *ctx, const IntlObject *object, JSValueConst start, JSValueConst end, bool is_parts)
{
    double times[2];
    if (JS_ToFloat64(ctx, &times[0], start) || JS_ToFloat64(ctx, &times[1], end))
        return JS_EXCEPTION;
    for (int i = 0; i < 2; i++) {
        if (!(fabs(times[i]) <= 8.64e15))
            return JS_ThrowRangeError(ctx, "Passed date is out of range");
        times[i] = trunc(times[i]) + 0.0;
    }
    JSValue result;
    INTL_FORMAT_TEXT(result, Bun__intlDateRange(&object->date.options, times[0], times[1], object->date.zone, is_parts, out, capacity));
    return result;
}

static LkValue intl_object_range(JSContext *ctx, LkCallFrame *frame, IntlObjectKind kind, bool is_parts)
{
    JSValue wrapper = js_dup(lk_decode(frame->this_value));
    LkInstance *instance = lk_instance_of(wrapper, intl_object_class(ctx, kind));
    JSValue start = frame->argc > 0 ? lk_decode(frame->argv[0]) : JS_UNDEFINED;
    JSValue end = frame->argc > 1 ? lk_decode(frame->argv[1]) : JS_UNDEFINED;
    JSValue result = JS_EXCEPTION;
    if (!instance)
        JS_ThrowTypeError(ctx, "Intl.%s.prototype.%s called on value that's not a %s", intl_object_names[kind],
            is_parts ? "formatRangeToParts" : "formatRange", intl_object_names[kind]);
    else if (JS_IsUndefined(start) || JS_IsUndefined(end))
        JS_ThrowTypeError(ctx, "%s is undefined", kind == INTL_OBJECT_DATE_TIME_FORMAT ? "startDate or endDate" : "start or end");
    else {
        const IntlObject *object = instance->native;
        result = kind == INTL_OBJECT_DATE_TIME_FORMAT ? intl_object_date_range(ctx, object, start, end, is_parts)
                                                      : intl_object_number_range(ctx, &object->number, start, end, is_parts);
        if (is_parts && !JS_IsException(result))
            result = intl_object_parts(ctx, result, true);
    }
    JS_FreeValue(ctx, wrapper);
    return intl_object_give(ctx, result);
}

static bool intl_object_add_number(JSContext *ctx, JSValueConst object, const char *name, int number)
{
    return intl_object_add(ctx, object, name, JS_NewInt32(ctx, number));
}

static bool intl_object_resolve_number(JSContext *ctx, JSValueConst out, const IntlFormatNumber *options)
{
    static const char *const styles[] = { "decimal", "percent", "currency", "unit" };
    static const char *const displays[] = { "symbol", "narrowSymbol", "code", "name" };
    static const char *const notations[] = { "standard", "scientific", "engineering", "compact" };
    static const char *const signs[] = { "auto", "never", "always", "exceptZero", "negative" };
    static const char *const modes[] = { "ceil", "floor", "expand", "trunc", "halfCeil", "halfFloor", "halfExpand", "halfTrunc", "halfEven" };
    static const char *const priorities[] = { "auto", "auto", "morePrecision", "lessPrecision" };
    static const char *const groupings[] = { NULL, "auto", "always", "min2" };
    static const char *const unit_displays[] = { "short", "narrow", "long" };

    char currency[4] = { options->currency[0], options->currency[1], options->currency[2], 0 };
    bool is_done = intl_object_add_text(ctx, out, "numberingSystem", "latn")
        && intl_object_add_text(ctx, out, "style", styles[options->style]);
    if (is_done && options->style == INTL_FORMAT_STYLE_CURRENCY)
        is_done = intl_object_add_text(ctx, out, "currency", currency)
            && intl_object_add_text(ctx, out, "currencyDisplay", displays[options->currency_display])
            && intl_object_add_text(ctx, out, "currencySign", options->accounting ? "accounting" : "standard");
    if (is_done && options->style == INTL_FORMAT_STYLE_UNIT) {
        char unit[64];
        int length = intl_format_unit_name(options->unit, unit, sizeof(unit));
        if (options->per_unit) {
            memcpy(unit + length, "-per-", 5);
            intl_format_unit_name(options->per_unit, unit + length + 5, sizeof(unit) - length - 5);
        }
        is_done = intl_object_add_text(ctx, out, "unit", unit)
            && intl_object_add_text(ctx, out, "unitDisplay", unit_displays[options->unit_display]);
    }
    is_done = is_done && intl_object_add_number(ctx, out, "minimumIntegerDigits", options->minimum_integer);
    if (is_done && options->digits != INTL_FORMAT_DIGITS_SIGNIFICANT)
        is_done = intl_object_add_number(ctx, out, "minimumFractionDigits", options->minimum_fraction)
            && intl_object_add_number(ctx, out, "maximumFractionDigits", options->maximum_fraction);
    if (is_done && options->digits != INTL_FORMAT_DIGITS_FRACTION)
        is_done = intl_object_add_number(ctx, out, "minimumSignificantDigits", options->minimum_significant)
            && intl_object_add_number(ctx, out, "maximumSignificantDigits", options->maximum_significant);
    is_done = is_done
        && (options->grouping ? intl_object_add_text(ctx, out, "useGrouping", groupings[options->grouping])
                              : intl_object_add(ctx, out, "useGrouping", JS_FALSE))
        && intl_object_add_text(ctx, out, "notation", notations[options->notation]);
    if (is_done && options->notation == INTL_FORMAT_NOTATION_COMPACT)
        is_done = intl_object_add_text(ctx, out, "compactDisplay", options->compact_long ? "long" : "short");
    return is_done && intl_object_add_text(ctx, out, "signDisplay", signs[options->sign_display])
        && intl_object_add_number(ctx, out, "roundingIncrement", options->rounding_increment)
        && intl_object_add_text(ctx, out, "roundingMode", modes[options->rounding_mode])
        && intl_object_add_text(ctx, out, "roundingPriority", priorities[options->digits])
        && intl_object_add_text(ctx, out, "trailingZeroDisplay", options->strip_if_integer ? "stripIfInteger" : "auto");
}

static bool intl_object_resolve_date(JSContext *ctx, JSValueConst out, const IntlObject *object)
{
    static const char *const texts[] = { NULL, "narrow", "short", "long" };
    static const char *const numbers[] = { NULL, "numeric", "2-digit" };
    static const char *const months[] = { NULL, "numeric", "2-digit", "narrow", "short", "long" };
    static const char *const zone_names[] = { NULL, "short", "long", "shortOffset", "longOffset" };
    static const char *const cycles[] = { NULL, "h11", "h12", "h23", "h24" };
    static const char *const styles[] = { NULL, "full", "long", "medium", "short" };

    IntlFormatDate fields;
    Bun__intlResolvedDate(&object->date.options, &fields);
    JSValue zone;
    INTL_FORMAT_TEXT(zone, Bun__intlZoneName(object->date.zone, out, capacity));
    bool is_done = intl_object_add_text(ctx, out, "calendar", "gregory")
        && intl_object_add_text(ctx, out, "numberingSystem", "latn");
    if (!is_done) {
        JS_FreeValue(ctx, zone);
        return false;
    }
    if (!intl_object_add(ctx, out, "timeZone", zone))
        return false;
    if (fields.hour_cycle)
        is_done = intl_object_add_text(ctx, out, "hourCycle", cycles[fields.hour_cycle])
            && intl_object_add(ctx, out, "hour12", JS_NewBool(ctx, fields.hour_cycle <= INTL_FORMAT_H12));
#define INTL_OBJECT_FIELD(field, property, values)                                     \
    if (is_done && fields.field)                                                       \
        is_done = intl_object_add_text(ctx, out, property, values[fields.field])
    INTL_OBJECT_FIELD(weekday, "weekday", texts);
    INTL_OBJECT_FIELD(era, "era", texts);
    INTL_OBJECT_FIELD(year, "year", numbers);
    INTL_OBJECT_FIELD(month, "month", months);
    INTL_OBJECT_FIELD(day, "day", numbers);
    INTL_OBJECT_FIELD(day_period, "dayPeriod", texts);
    INTL_OBJECT_FIELD(hour, "hour", numbers);
    INTL_OBJECT_FIELD(minute, "minute", numbers);
    INTL_OBJECT_FIELD(second, "second", numbers);
    if (is_done && fields.fraction_digits)
        is_done = intl_object_add_number(ctx, out, "fractionalSecondDigits", fields.fraction_digits);
    INTL_OBJECT_FIELD(zone_name, "timeZoneName", zone_names);
    INTL_OBJECT_FIELD(date_style, "dateStyle", styles);
    INTL_OBJECT_FIELD(time_style, "timeStyle", styles);
#undef INTL_OBJECT_FIELD
    return is_done;
}

static bool intl_object_resolve_collator(JSContext *ctx, JSValueConst out, uint32_t settings)
{
    const char *sensitivity = settings & COLLATION_CASE_LEVEL ? "case"
        : settings & COLLATION_PRIMARY                        ? "base"
        : settings & COLLATION_SECONDARY                      ? "accent"
                                                              : "variant";
    const char *case_first = settings & COLLATION_UPPER_FIRST ? "upper" : settings & COLLATION_LOWER_FIRST ? "lower" : "false";
    return intl_object_add_text(ctx, out, "usage", settings & COLLATION_SEARCH ? "search" : "sort")
        && intl_object_add_text(ctx, out, "sensitivity", sensitivity)
        && intl_object_add(ctx, out, "ignorePunctuation", JS_NewBool(ctx, settings & COLLATION_IGNORES_PUNCTUATION))
        && intl_object_add_text(ctx, out, "collation", "default")
        && intl_object_add(ctx, out, "numeric", JS_NewBool(ctx, settings & COLLATION_NUMERIC))
        && intl_object_add_text(ctx, out, "caseFirst", case_first);
}

static LkValue intl_object_resolved_options(JSContext *ctx, LkCallFrame *frame, IntlObjectKind kind)
{
    JSValue wrapper;
    LkInstance *instance = intl_object_this(ctx, frame, kind, "resolvedOptions", &wrapper);
    if (!instance)
        return LK_EMPTY;
    const IntlObject *object = instance->native;
    JSValue out = JS_NewObject(ctx);
    bool is_done = !JS_IsException(out) && intl_object_add_text(ctx, out, "locale", object->locale);
    if (is_done)
        is_done = kind == INTL_OBJECT_NUMBER_FORMAT ? intl_object_resolve_number(ctx, out, &object->number)
            : kind == INTL_OBJECT_DATE_TIME_FORMAT  ? intl_object_resolve_date(ctx, out, object)
                                                    : intl_object_resolve_collator(ctx, out, object->collation);
    JS_FreeValue(ctx, wrapper);
    if (!is_done) {
        JS_FreeValue(ctx, out);
        return LK_EMPTY;
    }
    return lk_own(ctx, out);
}

/// Appends the keyword `-key` or `-key-type` of a resolved locale, with `-u` before the first one.
static void intl_object_keyword(char locale[48], const char *key, const char *type)
{
    size_t length = strlen(locale);
    snprintf(locale + length, 48 - length, "%s-%s%s%s", strstr(locale, "-u-") ? "" : "-u", key, *type ? "-" : "", type);
}

/// A request for a language with the region of its own locale gives that locale, one with another region or none the
/// language alone. A request for a language that is not there gives `en-US`.
static void intl_object_locale(char locale[48], bool is_found, int language, bool is_home)
{
    const char *name = intl_options_languages[is_found ? language : 0][0];
    const char *region = intl_options_languages[is_found ? language : 0][1];
    snprintf(locale, 48, !is_found || is_home ? "%s-%s" : "%s", name, region);
}

static bool intl_object_read_number(JSContext *ctx, JSValueConst locales, JSValueConst options, IntlObject *object)
{
    IntlFormatLocale locale = { 0 };
    if (!intl_format_read_number(ctx, locales, options, &object->number, &locale))
        return false;
    intl_object_locale(object->locale, locale.is_found, locale.language, locale.is_home);
    if (!strcmp(locale.numbering, "latn"))
        intl_object_keyword(object->locale, "nu", "latn");
    return true;
}

static bool intl_object_read_date(JSContext *ctx, JSValueConst locales, JSValueConst options, IntlObject *object)
{
    static const char *const cycles[] = { NULL, "h11", "h12", "h23", "h24" };
    IntlFormatLocale locale = { 0 };
    if (!intl_format_read_date(ctx, locales, options, INTL_FORMAT_ANY, INTL_FORMAT_DATE, &object->date.options, &object->date.zone, &locale))
        return false;
    intl_object_locale(object->locale, locale.is_found, locale.language, locale.is_home);
    if (!strcmp(locale.calendar, "gregory"))
        intl_object_keyword(object->locale, "ca", "gregory");
    if (locale.hour_cycle && !locale.has_hour12 && object->date.options.hour_cycle == locale.hour_cycle)
        intl_object_keyword(object->locale, "hc", cycles[locale.hour_cycle]);
    if (!strcmp(locale.numbering, "latn"))
        intl_object_keyword(object->locale, "nu", "latn");
    return true;
}

static bool intl_object_read_collator(JSContext *ctx, JSValueConst locales, JSValueConst options, IntlObject *object)
{
    CollationLocale locale;
    if (!collation_read_locales(ctx, locales, &locale) || !collation_read_options(ctx, options, &locale, &object->collation))
        return false;
    int language = locale.is_found ? intl_options_language(locale.language) : -1;
    intl_object_locale(object->locale, language >= 0, language, language == 0 && locale.is_home);
    int case_first = object->collation & (COLLATION_UPPER_FIRST | COLLATION_LOWER_FIRST);
    if (locale.case_first >= 0 && locale.case_first == case_first)
        intl_object_keyword(object->locale, "kf", case_first == COLLATION_UPPER_FIRST ? "upper" : case_first ? "lower" : "false");
    bool numeric = object->collation & COLLATION_NUMERIC;
    if (locale.numeric >= 0 && locale.numeric == numeric)
        intl_object_keyword(object->locale, "kn", numeric ? "" : "false");
    return true;
}

static bool intl_object_make(JSContext *ctx);

/// `new Intl.X(locales, options)`. A format that is called without `new` on an object of its class stays on it.
static LkValue intl_object_construct(JSContext *ctx, LkCallFrame *frame, IntlObjectKind kind)
{
    IntlOptionsRealm *realm = intl_options_realm(ctx);
    JSValue new_target = lk_decode(frame->new_target);
    bool is_new = !JS_IsUndefined(new_target);
    JSValue prototype = JS_UNDEFINED;
    if (is_new) {
        prototype = JS_GetProperty(ctx, new_target, JS_ATOM_prototype);
        if (JS_IsException(prototype))
            return LK_EMPTY;
    }
    if (!JS_IsObject(prototype)) {
        JS_FreeValue(ctx, prototype);
        JSContext *home = is_new ? JS_GetFunctionRealm(ctx, new_target) : ctx;
        if (!home || !intl_object_make(home))
            return LK_EMPTY;
        prototype = JS_GetProperty(ctx, intl_options_realm(home)->constructors[kind], JS_ATOM_prototype);
        if (JS_IsException(prototype))
            return LK_EMPTY;
    }
    JSValue instance = JS_EXCEPTION;
    IntlObject *object = calloc(1, sizeof(*object));
    if (!object)
        JS_ThrowOutOfMemory(ctx);
    else {
        JSValue locales = frame->argc > 0 ? lk_decode(frame->argv[0]) : JS_UNDEFINED;
        JSValue options = frame->argc > 1 ? lk_decode(frame->argv[1]) : JS_UNDEFINED;
        bool is_read = kind == INTL_OBJECT_NUMBER_FORMAT ? intl_object_read_number(ctx, locales, options, object)
            : kind == INTL_OBJECT_DATE_TIME_FORMAT       ? intl_object_read_date(ctx, locales, options, object)
                                                         : intl_object_read_collator(ctx, locales, options, object);
        if (is_read)
            instance = lk_instance_create(ctx, intl_object_class(ctx, kind), prototype, object);
        if (JS_IsException(instance))
            free(object);
    }
    JS_FreeValue(ctx, prototype);
    if (JS_IsException(instance))
        return LK_EMPTY;
    JSValue this_val = lk_decode(frame->this_value);
    if (!is_new && kind != INTL_OBJECT_COLLATOR && JS_IsObject(this_val)) {
        int is_instance = JS_OrdinaryIsInstanceOf(ctx, this_val, lk_decode(frame->callee));
        if (is_instance) {
            JSAtom fallback = is_instance > 0 ? JS_ValueToAtom(ctx, realm->fallback) : JS_ATOM_NULL;
            bool is_kept = fallback != JS_ATOM_NULL
                && JS_DefinePropertyValue(ctx, this_val, fallback, js_dup(instance), JS_PROP_THROW) >= 0;
            JS_FreeAtom(ctx, fallback);
            JS_FreeValue(ctx, instance);
            return is_kept ? lk_own(ctx, js_dup(this_val)) : LK_EMPTY;
        }
    }
    return lk_own(ctx, instance);
}

#define INTL_OBJECT_METHOD(name, call, kind)                              \
    static LkValue name(JSContext *ctx, LkCallFrame *frame)               \
    {                                                                     \
        return call(ctx, frame, kind);                                    \
    }

INTL_OBJECT_METHOD(intl_object_collator, intl_object_construct, INTL_OBJECT_COLLATOR)
INTL_OBJECT_METHOD(intl_object_collator_compare, intl_object_bound_getter, INTL_OBJECT_COLLATOR)
INTL_OBJECT_METHOD(intl_object_collator_options, intl_object_resolved_options, INTL_OBJECT_COLLATOR)
#define INTL_OBJECT_RANGE(name, kind, is_parts)                           \
    static LkValue name(JSContext *ctx, LkCallFrame *frame)               \
    {                                                                     \
        return intl_object_range(ctx, frame, kind, is_parts);             \
    }

INTL_OBJECT_RANGE(intl_object_date_format_range, INTL_OBJECT_DATE_TIME_FORMAT, false)
INTL_OBJECT_RANGE(intl_object_date_range_to_parts, INTL_OBJECT_DATE_TIME_FORMAT, true)
INTL_OBJECT_RANGE(intl_object_number_format_range, INTL_OBJECT_NUMBER_FORMAT, false)
INTL_OBJECT_RANGE(intl_object_number_range_to_parts, INTL_OBJECT_NUMBER_FORMAT, true)
INTL_OBJECT_METHOD(intl_object_date, intl_object_construct, INTL_OBJECT_DATE_TIME_FORMAT)
INTL_OBJECT_METHOD(intl_object_date_format, intl_object_bound_getter, INTL_OBJECT_DATE_TIME_FORMAT)
INTL_OBJECT_METHOD(intl_object_date_to_parts, intl_object_format_to_parts, INTL_OBJECT_DATE_TIME_FORMAT)
INTL_OBJECT_METHOD(intl_object_date_options, intl_object_resolved_options, INTL_OBJECT_DATE_TIME_FORMAT)
INTL_OBJECT_METHOD(intl_object_number, intl_object_construct, INTL_OBJECT_NUMBER_FORMAT)
INTL_OBJECT_METHOD(intl_object_number_format, intl_object_bound_getter, INTL_OBJECT_NUMBER_FORMAT)
INTL_OBJECT_METHOD(intl_object_number_to_parts, intl_object_format_to_parts, INTL_OBJECT_NUMBER_FORMAT)
INTL_OBJECT_METHOD(intl_object_number_options, intl_object_resolved_options, INTL_OBJECT_NUMBER_FORMAT)

/// The region and language codes that have a successor, and the types of keywords that have one.
static const char intl_object_regions[] = " bu>MM dd>DE fx>FR tp>TL yd>YE zr>CD ";
static const char intl_object_types[] =
    " ca:islamicc>islamic-civil ca:ethiopic-amete-alem>ethioaa ks:primary>level1 ks:tertiary>level3"
    " ms:imperial>uksystem tz:cnckg>cnsha tz:eire>iedub tz:est>papty tz:gmt0>gmt tz:uct>utc tz:zulu>utc ";

typedef struct IntlObjectSubtag {
    const char *start;
    size_t length;
} IntlObjectSubtag;

typedef struct IntlObjectExtension {
    /// The subtags after the singleton, or a keyword of "u" with its types.
    IntlObjectSubtag text;
    char key[3];
} IntlObjectExtension;

static int intl_object_compare_text(const void *a, const void *b)
{
    const IntlObjectSubtag *first = a, *second = b;
    int order = memcmp(first->start, second->start, min_int(first->length, second->length));
    return order ? order : (int)first->length - (int)second->length;
}

static int intl_object_compare_extension(const void *a, const void *b)
{
    const IntlObjectExtension *first = a, *second = b;
    int order = strcmp(first->key, second->key);
    return order ? order : (first->text.start > second->text.start) - (first->text.start < second->text.start);
}

static void intl_object_write(DynBuf *out, const char *text, size_t length)
{
    if (out->size)
        dbuf_putc(out, '-');
    dbuf_put(out, (const uint8_t *)text, length);
}

/// The successor of `text` in a list of `old>new`, or NULL. `*length` is its length.
static const char *intl_object_successor(const char *list, const char *prefix, const char *text, size_t text_length, size_t *length)
{
    char wanted[64];
    int size = snprintf(wanted, sizeof(wanted), " %s%.*s>", prefix, (int)text_length, text);
    const char *found = size < (int)sizeof(wanted) ? strstr(list, wanted) : NULL;
    if (!found)
        return NULL;
    found += size;
    *length = strcspn(found, " ");
    return found;
}

/// A keyword `key-type…` of the extension "u": with the current type, and without the type "true".
static void intl_object_write_keyword(DynBuf *out, const IntlObjectSubtag *keyword)
{
    char prefix[4] = { keyword->start[0], keyword->start[1], ':', 0 };
    const char *type = keyword->length > 3 ? keyword->start + 3 : "";
    size_t length = keyword->length > 3 ? keyword->length - 3 : 0;
    size_t successor_length;
    const char *successor = intl_object_successor(intl_object_types, prefix, type, length, &successor_length);
    if (successor) {
        type = successor;
        length = successor_length;
    }
    bool is_flag = keyword->start[0] == 'k' && strchr("bchkn", keyword->start[1]);
    if ((length == 4 && !memcmp(type, "true", 4)) || (is_flag && length == 3 && !memcmp(type, "yes", 3)))
        length = 0;
    intl_object_write(out, keyword->start, 2);
    if (length)
        intl_object_write(out, type, length);
}

/// `CanonicalizeUnicodeLocaleId` for a tag that is valid and in lower case: the case of the subtags, the codes that have
/// a successor, and the order of variants, extensions and keywords.
static bool intl_object_canonicalize(const char *tag, size_t length, DynBuf *out)
{
    size_t count = 0;
    for (size_t i = 0; i <= length; i++)
        count += i == length || tag[i] == '-';
    IntlObjectSubtag *subtags = malloc(count * sizeof(*subtags));
    IntlObjectExtension *extensions = malloc(count * sizeof(*extensions));
    bool is_done = subtags && extensions;
    if (!is_done)
        goto end;
    for (size_t i = 0, start = 0, n = 0; i <= length; i++)
        if (i == length || tag[i] == '-') {
            subtags[n++] = (IntlObjectSubtag){ tag + start, i - start };
            start = i + 1;
        }

    size_t i = 0;
    IntlObjectSubtag language = subtags[i++];
    size_t successor_length;
    const char *successor = intl_object_successor(intl_options_language_aliases, "", language.start, language.length, &successor_length);
    if (successor)
        language = (IntlObjectSubtag){ successor, successor_length };
    intl_object_write(out, language.start, language.length);
    if (i < count && subtags[i].length == 4 && !is_digit(subtags[i].start[0])) {
        char title[4];
        memcpy(title, subtags[i++].start, 4);
        title[0] -= 'a' - 'A';
        intl_object_write(out, title, 4);
    }
    if (i < count && (subtags[i].length == 2 || (subtags[i].length == 3 && is_digit(subtags[i].start[0])))) {
        IntlObjectSubtag region = subtags[i++];
        char upper[3];
        for (size_t c = 0; c < region.length; c++)
            upper[c] = is_digit(region.start[c]) ? region.start[c] : region.start[c] - ('a' - 'A');
        successor = intl_object_successor(intl_object_regions, "", region.start, region.length, &successor_length);
        intl_object_write(out, successor ? successor : upper, successor ? successor_length : region.length);
    }

    size_t first_variant = i;
    while (i < count && subtags[i].length > 1)
        i++;
    qsort(subtags + first_variant, i - first_variant, sizeof(*subtags), intl_object_compare_text);
    for (size_t v = first_variant; v < i; v++)
        intl_object_write(out, subtags[v].start, subtags[v].length);

    size_t extension_count = 0;
    while (i < count && subtags[i].start[0] != 'x') {
        size_t first = i++;
        while (i < count && subtags[i].length > 1)
            i++;
        IntlObjectExtension *extension = &extensions[extension_count++];
        *extension = (IntlObjectExtension){
            .text = { subtags[first].start, (size_t)(subtags[i - 1].start + subtags[i - 1].length - subtags[first].start) },
            .key = { subtags[first].start[0] },
        };
    }
    qsort(extensions, extension_count, sizeof(*extensions), intl_object_compare_extension);
    for (size_t e = 0; e < extension_count; e++) {
        IntlObjectSubtag text = extensions[e].text;
        if (extensions[e].key[0] != 'u') {
            intl_object_write(out, text.start, text.length);
            continue;
        }
        intl_object_write(out, "u", 1);
        const char *end = text.start + text.length;
        IntlObjectSubtag *attributes = subtags;
        size_t attribute_count = 0, keyword_count = 0;
        IntlObjectExtension *keywords = extensions + extension_count;
        for (const char *start = text.start + 2; start < end;) {
            const char *next = memchr(start, '-', end - start);
            size_t size = (next ? next : end) - start;
            if (size == 2) {
                IntlObjectExtension *keyword = &keywords[keyword_count++];
                *keyword = (IntlObjectExtension){ .text = { start, size }, .key = { start[0], start[1] } };
            } else if (keyword_count)
                keywords[keyword_count - 1].text.length = start + size - keywords[keyword_count - 1].text.start;
            else
                attributes[attribute_count++] = (IntlObjectSubtag){ start, size };
            start += size + 1;
        }
        qsort(attributes, attribute_count, sizeof(*attributes), intl_object_compare_text);
        for (size_t a = 0; a < attribute_count; a++)
            if (!a || intl_object_compare_text(&attributes[a], &attributes[a - 1]))
                intl_object_write(out, attributes[a].start, attributes[a].length);
        qsort(keywords, keyword_count, sizeof(*keywords), intl_object_compare_extension);
        for (size_t k = 0; k < keyword_count; k++)
            if (!k || strcmp(keywords[k].key, keywords[k - 1].key))
                intl_object_write_keyword(out, &keywords[k].text);
    }
    if (i < count)
        intl_object_write(out, subtags[i].start, tag + length - subtags[i].start);
end:
    free(subtags);
    free(extensions);
    return is_done && !dbuf_error(out);
}

typedef struct IntlObjectList {
    JSContext *ctx;
    JSValue array;
    uint32_t length;
    bool is_supported_only;
    bool has_failed;
} IntlObjectList;

/// Adds the canonical form of a tag to the list, once.
static void intl_object_list_tag(void *opaque, const IntlOptionsTag *tag)
{
    IntlObjectList *list = opaque;
    JSContext *ctx = list->ctx;
    if (list->has_failed || (list->is_supported_only && intl_options_language(tag->language) < 0))
        return;
    DynBuf buffer;
    js_dbuf_init(ctx, &buffer);
    JSValue text = intl_object_canonicalize(tag->text, tag->length, &buffer)
        ? JS_NewStringLen(ctx, (const char *)buffer.buf, buffer.size)
        : JS_ThrowOutOfMemory(ctx);
    dbuf_free(&buffer);
    bool is_there = false;
    for (uint32_t i = 0; !is_there && i < list->length && !JS_IsException(text); i++) {
        JSValue other = JS_GetPropertyUint32(ctx, list->array, i);
        is_there = JS_IsStrictEqual(ctx, text, other);
        JS_FreeValue(ctx, other);
    }
    if (is_there)
        JS_FreeValue(ctx, text);
    else if (JS_IsException(text) || JS_DefinePropertyValueUint32(ctx, list->array, list->length++, text, JS_PROP_C_W_E) < 0)
        list->has_failed = true;
}

static LkValue intl_object_locale_list(JSContext *ctx, JSValueConst locales, bool is_supported_only)
{
    IntlObjectList list = { .ctx = ctx, .array = JS_NewArray(ctx), .is_supported_only = is_supported_only };
    if (JS_IsException(list.array))
        return LK_EMPTY;
    if (!intl_options_read_locales(ctx, locales, intl_object_list_tag, &list) || list.has_failed) {
        JS_FreeValue(ctx, list.array);
        return LK_EMPTY;
    }
    return lk_own(ctx, list.array);
}

static LkValue intl_object_get_canonical_locales(JSContext *ctx, LkCallFrame *frame)
{
    return intl_object_locale_list(ctx, frame->argc > 0 ? lk_decode(frame->argv[0]) : JS_UNDEFINED, false);
}

static LkValue intl_object_supported_locales_of(JSContext *ctx, LkCallFrame *frame)
{
    static const char *const matchers[] = { "lookup", "best fit" };
    LkValue list = intl_object_locale_list(ctx, frame->argc > 0 ? lk_decode(frame->argv[0]) : JS_UNDEFINED, true);
    JSValue options = frame->argc > 1 ? lk_decode(frame->argv[1]) : JS_UNDEFINED;
    if (list == LK_EMPTY || JS_IsUndefined(options))
        return list;
    JSValue object = JS_ToObject(ctx, options);
    if (JS_IsException(object))
        return LK_EMPTY;
    int matcher = intl_options_choice(ctx, object, "localeMatcher", matchers, countof(matchers), "localeMatcher must be either \"lookup\" or \"best fit\"");
    JS_FreeValue(ctx, object);
    return matcher == -2 ? LK_EMPTY : list;
}

static LkValue intl_object_supported_values_of(JSContext *ctx, LkCallFrame *frame)
{
    static const char latn[] = "latn", gregory[] = "gregory";
    size_t length;
    const char *key = intl_options_to_utf8(ctx, frame->argc > 0 ? lk_decode(frame->argv[0]) : JS_UNDEFINED, &length);
    if (!key)
        return LK_EMPTY;
    JSValue result = JS_EXCEPTION;
    bool is_currency = !strcmp(key, "currency");
    if (strlen(key) != length)
        JS_ThrowRangeError(ctx, "Unknown key for Intl.supportedValuesOf");
    else if (is_currency || !strcmp(key, "timeZone")) {
        JSValue list;
        INTL_FORMAT_TEXT(list, Bun__intlSupported(is_currency, out, capacity));
        size_t size;
        const char *text = JS_IsException(list) ? NULL : JS_ToCStringLen(ctx, &size, list);
        JS_FreeValue(ctx, list);
        if (text) {
            result = intl_object_split(ctx, text, size, 0);
            JS_FreeCString(ctx, text);
        }
    } else if (!strcmp(key, "calendar"))
        result = intl_object_split(ctx, gregory, sizeof(gregory), 0);
    else if (!strcmp(key, "numberingSystem"))
        result = intl_object_split(ctx, latn, sizeof(latn), 0);
    else if (!strcmp(key, "collation"))
        result = JS_NewArray(ctx);
    else if (!strcmp(key, "unit"))
        result = intl_object_split(ctx, intl_format_units + 1, strlen(intl_format_units + 1), ' ');
    else
        JS_ThrowRangeError(ctx, "Unknown key for Intl.supportedValuesOf");
    JS_FreeCString(ctx, key);
    return intl_object_give(ctx, result);
}

typedef struct IntlObjectFunction {
    const char *name;
    uint8_t length;
    bool is_getter;
    LkHostFunction *function;
} IntlObjectFunction;

static const IntlObjectFunction intl_object_functions[] = {
    { "getCanonicalLocales", 1, false, intl_object_get_canonical_locales },
    { "supportedValuesOf", 1, false, intl_object_supported_values_of },
};

static const IntlObjectFunction intl_object_collator_members[] = {
    { "compare", 0, true, intl_object_collator_compare },
    { "resolvedOptions", 0, false, intl_object_collator_options },
};

static const IntlObjectFunction intl_object_date_members[] = {
    { "format", 0, true, intl_object_date_format },
    { "formatRange", 2, false, intl_object_date_format_range },
    { "formatRangeToParts", 2, false, intl_object_date_range_to_parts },
    { "formatToParts", 1, false, intl_object_date_to_parts },
    { "resolvedOptions", 0, false, intl_object_date_options },
};

static const IntlObjectFunction intl_object_number_members[] = {
    { "format", 0, true, intl_object_number_format },
    { "formatRange", 2, false, intl_object_number_format_range },
    { "formatRangeToParts", 2, false, intl_object_number_range_to_parts },
    { "formatToParts", 1, false, intl_object_number_to_parts },
    { "resolvedOptions", 0, false, intl_object_number_options },
};

typedef struct IntlObjectConstructor {
    LkHostFunction *function;
    const IntlObjectFunction *members;
    size_t member_count;
    const char *tag;
} IntlObjectConstructor;

static const IntlObjectConstructor intl_object_constructors[] = {
    { intl_object_collator, intl_object_collator_members, countof(intl_object_collator_members), "Intl.Collator" },
    { intl_object_date, intl_object_date_members, countof(intl_object_date_members), "Intl.DateTimeFormat" },
    { intl_object_number, intl_object_number_members, countof(intl_object_number_members), "Intl.NumberFormat" },
};

static bool intl_object_define_functions(JSContext *ctx, JSValueConst object, const IntlObjectFunction *functions, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        const IntlObjectFunction *entry = &functions[i];
        char getter_name[32];
        snprintf(getter_name, sizeof(getter_name), "get %s", entry->name);
        JSValue function = lk_new_host_function(ctx, entry->is_getter ? getter_name : entry->name, entry->length, entry->function, false);
        if (JS_IsException(function))
            return false;
        if (!entry->is_getter) {
            if (JS_DefinePropertyValueStr(ctx, object, entry->name, function, JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) < 0)
                return false;
            continue;
        }
        JSAtom name = JS_NewAtom(ctx, entry->name);
        int defined = name == JS_ATOM_NULL
            ? -1
            : JS_DefineProperty(ctx, object, name, JS_UNDEFINED, function, JS_UNDEFINED, JS_PROP_HAS_GET | JS_PROP_HAS_CONFIGURABLE | JS_PROP_CONFIGURABLE);
        JS_FreeAtom(ctx, name);
        JS_FreeValue(ctx, function);
        if (defined < 0)
            return false;
    }
    return true;
}

static bool intl_object_define_tag(JSContext *ctx, JSValueConst object, const char *tag)
{
    JSValue text = JS_NewString(ctx, tag);
    return !JS_IsException(text) && JS_DefinePropertyValue(ctx, object, JS_ATOM_Symbol_toStringTag, text, JS_PROP_CONFIGURABLE) >= 0;
}

static bool intl_object_define_constructor(JSContext *ctx, JSValueConst intl, IntlObjectKind kind)
{
    const IntlObjectConstructor *entry = &intl_object_constructors[kind];
    IntlOptionsRealm *realm = intl_options_realm(ctx);
    JSValue prototype = JS_NewObject(ctx);
    JSValue constructor = lk_new_host_function(ctx, intl_object_names[kind], 0, entry->function, true);
    JSValue supported = lk_new_host_function(ctx, "supportedLocalesOf", 1, intl_object_supported_locales_of, false);
    bool is_done = !JS_IsException(prototype) && !JS_IsException(constructor) && !JS_IsException(supported)
        && JS_DefinePropertyValueStr(ctx, constructor, "supportedLocalesOf", js_dup(supported), JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) >= 0
        && JS_DefinePropertyValue(ctx, constructor, JS_ATOM_prototype, js_dup(prototype), 0) >= 0
        && intl_object_define_functions(ctx, prototype, entry->members, entry->member_count)
        && JS_DefinePropertyValue(ctx, prototype, JS_ATOM_constructor, js_dup(constructor), JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) >= 0
        && intl_object_define_tag(ctx, prototype, entry->tag)
        && JS_DefinePropertyValueStr(ctx, intl, intl_object_names[kind], js_dup(constructor), JS_PROP_WRITABLE | JS_PROP_CONFIGURABLE) >= 0;
    if (is_done) {
        JS_FreeValue(ctx, realm->constructors[kind]);
        realm->constructors[kind] = js_dup(constructor);
    }
    JS_FreeValue(ctx, supported);
    JS_FreeValue(ctx, constructor);
    JS_FreeValue(ctx, prototype);
    return is_done;
}

/// `(language, key)`: the name under a key of `bun_intl::names` in a language, `undefined` if there is none.
static LkValue intl_object_display_name(JSContext *ctx, LkCallFrame *frame)
{
    size_t length, code_length;
    const char *code = intl_options_to_utf8(ctx, frame->argc > 0 ? lk_decode(frame->argv[0]) : JS_UNDEFINED, &code_length);
    if (!code)
        return LK_EMPTY;
    int language = intl_options_language(code);
    JS_FreeCString(ctx, code);
    const char *key = intl_options_to_utf8(ctx, frame->argc > 1 ? lk_decode(frame->argv[1]) : JS_UNDEFINED, &length);
    if (!key)
        return LK_EMPTY;
    uint8_t name[512];
    size_t size = Bun__intlDisplayName(language < 0 ? 0 : language, (const uint8_t *)key, length, name, sizeof(name));
    JS_FreeCString(ctx, key);
    return size > sizeof(name) ? LK_UNDEFINED : intl_object_give(ctx, JS_NewStringLen(ctx, (const char *)name, size));
}

/// `(locale, tag)`: keeps the tag of an `Intl.Locale` where a list of locales of every realm finds it.
static LkValue intl_object_brand(JSContext *ctx, LkCallFrame *frame)
{
    IntlOptionsRuntime *runtime = intl_options_runtime(JS_GetRuntime(ctx));
    if (frame->argc < 2 || !JS_IsObject(lk_decode(frame->argv[0])))
        return LK_UNDEFINED;
    return JS_DefinePropertyValue(ctx, lk_decode(frame->argv[0]), runtime->locale_tag, js_dup(lk_decode(frame->argv[1])), 0) < 0
        ? LK_EMPTY
        : LK_UNDEFINED;
}

/// The private name of `intl_object_brand`, made once for a runtime. False with an exception.
static bool intl_object_make_brand(JSContext *ctx)
{
    IntlOptionsRuntime *runtime = intl_options_runtime(JS_GetRuntime(ctx));
    if (runtime->locale_tag != JS_ATOM_NULL)
        return true;
    JSValue symbol = JS_NewPrivateSymbol(ctx, "localeTag");
    if (JS_IsException(symbol))
        return false;
    runtime->locale_tag = JS_ValueToAtom(ctx, symbol);
    JS_FreeValue(ctx, symbol);
    return runtime->locale_tag != JS_ATOM_NULL;
}

/// Lets `src/js/internal/intl.ts` add the classes that are written in JavaScript. A context of `node:vm` has no built-in
/// modules before this.
static bool intl_object_define_classes(JSContext *ctx, JSValueConst intl)
{
    static const char module_name[] = "internal:intl";
    if (!lk_builtins_init(ctx) || !intl_object_make_brand(ctx))
        return false;
    int32_t id = lk_builtin_module_id(module_name, sizeof(module_name) - 1);
    if (id < 0) {
        JS_ThrowInternalError(ctx, "there is no built-in module %s", module_name);
        return false;
    }
    LkValue module = lk_builtin_module(ctx, id);
    if (module == LK_EMPTY)
        return false;
    JSValue arguments[] = {
        js_dup(intl),
        lk_new_host_function(ctx, "displayName", 2, intl_object_display_name, false),
        lk_new_host_function(ctx, "brand", 2, intl_object_brand, false),
    };
    JSValue result = JS_IsException(arguments[1]) || JS_IsException(arguments[2])
        ? JS_EXCEPTION
        : JS_Call(ctx, lk_decode(module), JS_UNDEFINED, countof(arguments), vc(arguments));
    for (size_t i = 0; i < countof(arguments); i++)
        JS_FreeValue(ctx, arguments[i]);
    bool is_done = !JS_IsException(result);
    JS_FreeValue(ctx, result);
    return is_done;
}

/// Makes the `Intl` of this realm if it is not there. False with an exception.
static bool intl_object_make(JSContext *ctx)
{
    IntlOptionsRealm *realm = intl_options_realm(ctx);
    if (!realm->is_made) {
        realm->object = JS_UNDEFINED;
        for (int i = 0; i < INTL_OBJECT_KINDS; i++)
            realm->constructors[i] = JS_UNDEFINED;
        realm->fallback = JS_NewSymbol(ctx, "IntlLegacyConstructedSymbol", false);
        if (JS_IsException(realm->fallback))
            return false;
        realm->is_made = true;
    }
    if (!JS_IsUndefined(realm->object))
        return true;
    JSValue intl = JS_NewObject(ctx);
    if (JS_IsException(intl))
        return false;
    bool is_done = intl_object_define_functions(ctx, intl, intl_object_functions, countof(intl_object_functions));
    for (int i = 0; is_done && i < INTL_OBJECT_KINDS; i++)
        is_done = intl_object_define_constructor(ctx, intl, i);
    is_done = is_done && intl_object_define_classes(ctx, intl) && intl_object_define_tag(ctx, intl, "Intl");
    if (is_done)
        realm->object = intl;
    else
        JS_FreeValue(ctx, intl);
    return is_done;
}

/// `globalThis.Intl` of this realm.
LkValue lk_intl_object(JSContext *ctx)
{
    return intl_object_make(ctx) ? lk_own(ctx, js_dup(intl_options_realm(ctx)->object)) : LK_EMPTY;
}
