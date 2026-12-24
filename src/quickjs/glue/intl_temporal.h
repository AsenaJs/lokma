/// `Temporal` in `Intl.DateTimeFormat` and in `toLocaleString`: `HandleDateTimeValue` and `GetDateTimeFormat` of
/// ECMA-402 as the stock `bun` does them. `intl_object.c` includes this file, `src/temporal/locale.rs` reads the objects.

#include "../realm.h"

enum {
    INTL_TEMPORAL_NONE,
    INTL_TEMPORAL_INSTANT,
    INTL_TEMPORAL_PLAIN_DATE_TIME,
    INTL_TEMPORAL_PLAIN_DATE,
    INTL_TEMPORAL_PLAIN_TIME,
    INTL_TEMPORAL_ZONED_DATE_TIME,
    INTL_TEMPORAL_PLAIN_YEAR_MONTH,
    INTL_TEMPORAL_PLAIN_MONTH_DAY,
    INTL_TEMPORAL_DURATION,
};

/// What `TemporalForFormat` of `src/temporal/locale.rs` is, field by field.
typedef struct IntlTemporal {
    double ms;
    char calendar[24];
    char zone[64];
} IntlTemporal;

uint8_t Bun__Temporal__forFormat(LkValue value, IntlTemporal *out);

/// `Bun__Temporal__forFormat` once there can be an object of `Temporal` in the process (`lk_temporal_use` in `temporal.c`).
/// A program that uses `Intl` alone refers to nothing of `Temporal`, so a cut leaves it out.
LkTemporalReader *_Atomic lk_temporal_reader;

bool Bun__intlStyleFields(const IntlFormatDate *options, int64_t zone, IntlFormatDate *out);

#define INTL_TEMPORAL_NO_FIELDS "DateTimeFormat has no fields applicable to this Temporal type"
#define INTL_TEMPORAL_NO_ZONED "Temporal.ZonedDateTime is not supported in Intl.DateTimeFormat; use toLocaleString() or convert to PlainDateTime first"

/// The kind of `value`. A `Duration` counts as none: a format takes it as any other object.
static int intl_temporal_kind(JSContext *ctx, JSValueConst value, IntlTemporal *out)
{
    LkTemporalReader *read = atomic_load_explicit(&lk_temporal_reader, memory_order_relaxed);
    if (!read || !JS_IsObject(value) || JS_GetClassID(value) == JS_CLASS_DATE)
        return INTL_TEMPORAL_NONE;
    int kind = read(lk_peek(value), out);
    return kind == INTL_TEMPORAL_DURATION ? INTL_TEMPORAL_NONE : kind;
}

static bool intl_temporal_has_date(int kind)
{
    return kind != INTL_TEMPORAL_PLAIN_TIME;
}

static bool intl_temporal_has_time(int kind)
{
    return kind == INTL_TEMPORAL_INSTANT || kind == INTL_TEMPORAL_PLAIN_DATE_TIME || kind == INTL_TEMPORAL_PLAIN_TIME
        || kind == INTL_TEMPORAL_ZONED_DATE_TIME;
}

/// The calendar of a format.
static void intl_temporal_calendar_of(uint32_t locale, char calendar[static 32])
{
    size_t length = Bun__intlLocaleText(locale, INTL_OBJECT_CALENDAR, (uint8_t *)calendar, 31);
    calendar[length < 32 ? length : 0] = 0;
}

/// A calendar of the object that is not that of the format. `iso8601` of a date fits every format.
static bool intl_temporal_check_calendar(JSContext *ctx, int kind, const IntlTemporal *value, uint32_t locale)
{
    if (kind == INTL_TEMPORAL_INSTANT || kind == INTL_TEMPORAL_PLAIN_TIME)
        return true;
    char calendar[32];
    intl_temporal_calendar_of(locale, calendar);
    bool is_exact = kind == INTL_TEMPORAL_PLAIN_YEAR_MONTH || kind == INTL_TEMPORAL_PLAIN_MONTH_DAY;
    if (!strcmp(value->calendar, calendar) || (!is_exact && !strcmp(value->calendar, "iso8601")))
        return true;
    JS_ThrowRangeError(ctx, kind == INTL_TEMPORAL_ZONED_DATE_TIME
            ? "ZonedDateTime calendar does not match locale calendar"
            : "Temporal object's calendar does not match DateTimeFormat calendar");
    return false;
}

/// The styles of a format for a kind: the part that the kind has. A plain kind keeps the pattern of the styles unless
/// something has to leave it: a date or a time, the zone of a long time, or the year of the Chinese calendars, which is
/// no `y`. Then the fields of the pattern are what is asked for, with one `G` for an era.
static bool intl_temporal_adapt_styles(JSContext *ctx, int kind, IntlFormatDate *out, int64_t zone)
{
    bool is_removed = false;
    if (!intl_temporal_has_date(kind) && out->date_style) {
        out->date_style = 0;
        is_removed = true;
    }
    if (!intl_temporal_has_time(kind) && out->time_style) {
        out->time_style = 0;
        is_removed = true;
    }
    if (!out->date_style && !out->time_style) {
        JS_ThrowTypeError(ctx, INTL_TEMPORAL_NO_FIELDS);
        return false;
    }
    if (kind == INTL_TEMPORAL_INSTANT || kind == INTL_TEMPORAL_ZONED_DATE_TIME)
        return true;
    bool is_year_month = kind == INTL_TEMPORAL_PLAIN_YEAR_MONTH, is_month_day = kind == INTL_TEMPORAL_PLAIN_MONTH_DAY;
    char calendar[32];
    intl_temporal_calendar_of(out->locale, calendar);
    bool has_cyclic_year = out->date_style && (!strcmp(calendar, "chinese") || !strcmp(calendar, "dangi"));
    bool has_zone = out->time_style && out->time_style < 3;
    if (!is_removed && !has_zone && !has_cyclic_year && !is_year_month && !is_month_day)
        return true;
    IntlFormatDate fields;
    if (!Bun__intlStyleFields(out, zone, &fields)) {
        intl_format_failed(ctx);
        return false;
    }
    out->date_style = out->time_style = out->zone_name = 0;
    out->era = is_month_day || !fields.era ? 0 : INTL_FORMAT_ERA_OF_PATTERN;
    out->weekday = is_year_month || is_month_day ? 0 : fields.weekday;
    out->year = is_month_day ? 0 : fields.year;
    out->month = fields.month;
    out->day = is_year_month ? 0 : fields.day;
    out->day_period = fields.day_period;
    out->hour = fields.hour;
    out->minute = fields.minute;
    out->second = fields.second;
    out->fraction_digits = fields.fraction_digits;
    return true;
}

/// The fields of a format for a kind: those that were asked for and that the kind has, or the ones of the kind.
static bool intl_temporal_adapt_fields(JSContext *ctx, int kind, IntlFormatDate *out)
{
    bool is_any = out->weekday || out->year || out->month || out->day || out->day_period || out->hour || out->minute
        || out->second || out->fraction_digits;
    bool has_year = kind != INTL_TEMPORAL_PLAIN_TIME && kind != INTL_TEMPORAL_PLAIN_MONTH_DAY;
    bool has_day = kind != INTL_TEMPORAL_PLAIN_YEAR_MONTH && kind != INTL_TEMPORAL_PLAIN_TIME;
    bool has_weekday = has_day && kind != INTL_TEMPORAL_PLAIN_MONTH_DAY;
    if (!has_year)
        out->era = out->year = 0;
    if (!has_day)
        out->day = 0;
    if (!has_weekday)
        out->weekday = 0;
    if (!intl_temporal_has_date(kind))
        out->month = 0;
    if (!intl_temporal_has_time(kind))
        out->day_period = out->hour = out->minute = out->second = out->fraction_digits = 0;
    if (out->weekday || out->year || out->month || out->day || out->day_period || out->hour || out->minute || out->second
        || out->fraction_digits)
        return true;
    if (is_any) {
        JS_ThrowTypeError(ctx, INTL_TEMPORAL_NO_FIELDS);
        return false;
    }
    if (has_year)
        out->year = 1;
    if (intl_temporal_has_date(kind))
        out->month = 1;
    if (has_day)
        out->day = 1;
    if (intl_temporal_has_time(kind))
        out->hour = out->minute = out->second = 1;
    if (kind == INTL_TEMPORAL_ZONED_DATE_TIME && !out->zone_name)
        out->zone_name = 1;
    return true;
}

/// What `value` is formatted with, from what was asked for. `is_method` is for `toLocaleString`, whose format has the
/// hour cycle of the options. A format of `Intl` has one only if a time was asked for.
static bool intl_temporal_adapt(JSContext *ctx, int kind, const IntlTemporal *value, const IntlFormatDate *asked,
    bool is_method, IntlFormatDate *out, int64_t *zone)
{
    *out = *asked;
    if (!intl_temporal_check_calendar(ctx, kind, value, asked->locale))
        return false;
    bool has_asked_time = asked->day_period || asked->hour || asked->minute || asked->second || asked->fraction_digits
        || asked->time_style;
    if (!has_asked_time) {
        if (!is_method)
            out->hour_cycle = out->hour12 = 0;
        else if (kind == INTL_TEMPORAL_INSTANT && out->hour_cycle)
            out->hour12 = INTL_FORMAT_HOUR12_OVER_LOCALE;
    }
    if (kind != INTL_TEMPORAL_INSTANT && kind != INTL_TEMPORAL_ZONED_DATE_TIME) {
        out->zone_name = 0;
        *zone = Bun__intlZone((const uint8_t *)"UTC", 3);
    }
    return out->date_style || out->time_style ? intl_temporal_adapt_styles(ctx, kind, out, *zone)
                                              : intl_temporal_adapt_fields(ctx, kind, out);
}

/// `format` and `formatToParts` of a `DateTimeFormat` for a `Temporal` object.
static JSValue intl_temporal_format(JSContext *ctx, const IntlObject *object, int kind, const IntlTemporal *value, bool is_parts)
{
    if (kind == INTL_TEMPORAL_ZONED_DATE_TIME)
        return JS_ThrowTypeError(ctx, INTL_TEMPORAL_NO_ZONED);
    IntlFormatDate asked = object->date.options, options;
    if (object->date.is_defaulted)
        asked.year = asked.month = asked.day = 0;
    int64_t zone = object->date.zone;
    if (!intl_temporal_adapt(ctx, kind, value, &asked, false, &options, &zone))
        return JS_EXCEPTION;
    if (!is_parts)
        return intl_format_date(ctx, &options, value->ms, zone);
    JSValue result;
    INTL_FORMAT_TEXT(result, Bun__intlDateParts(&options, value->ms, zone, out, capacity));
    return intl_object_parts(ctx, result, false);
}

/// `formatRange` and `formatRangeToParts` if one of the ends is of `Temporal`: both are of one kind.
static JSValue intl_temporal_range(JSContext *ctx, const IntlObject *object, const int *kinds, const IntlTemporal *values, bool is_parts)
{
    if (kinds[0] != kinds[1])
        return JS_ThrowTypeError(ctx, "formatRange requires both arguments to be the same Temporal type");
    if (kinds[0] == INTL_TEMPORAL_ZONED_DATE_TIME)
        return JS_ThrowTypeError(ctx, INTL_TEMPORAL_NO_ZONED);
    IntlFormatDate asked = object->date.options, options;
    if (object->date.is_defaulted)
        asked.year = asked.month = asked.day = 0;
    int64_t zone = object->date.zone;
    for (int i = 0; i < 2; i++) {
        zone = object->date.zone;
        if (!intl_temporal_adapt(ctx, kinds[i], &values[i], &asked, false, &options, &zone))
            return JS_EXCEPTION;
    }
    JSValue result;
    INTL_FORMAT_TEXT(result, Bun__intlDateRange(&options, values[0].ms, values[1].ms, zone, is_parts, out, capacity));
    return result;
}

/// `toLocaleString` of a `Duration`: what our `Intl.DurationFormat` writes, whatever the program has put in its place.
static JSValue intl_temporal_duration(JSContext *ctx, JSValueConst value, JSValueConst locales, JSValueConst options)
{
    if (!intl_object_make(ctx))
        return JS_EXCEPTION;
    JSValueConst arguments[] = { locales, options };
    JSValue format = JS_CallConstructor(ctx, intl_options_realm(ctx)->duration_format, countof(arguments), arguments);
    if (JS_IsException(format))
        return format;
    JSAtom name = JS_NewAtom(ctx, "format");
    JSValue result = name == JS_ATOM_NULL ? JS_EXCEPTION : JS_Invoke(ctx, format, name, 1, &value);
    JS_FreeAtom(ctx, name);
    JS_FreeValue(ctx, format);
    return result;
}

/// `toLocaleString` of the eight classes of `Temporal`, which have checked `value`.
LkValue lk_temporal_to_locale_string(JSContext *ctx, LkValue value, LkValue locales, LkValue options)
{
    IntlTemporal temporal;
    int kind = Bun__Temporal__forFormat(value, &temporal);
    if (kind == INTL_TEMPORAL_DURATION)
        return intl_object_give(ctx, intl_temporal_duration(ctx, lk_decode(value), lk_decode(locales), lk_decode(options)));
    IntlFormatParts required = kind == INTL_TEMPORAL_PLAIN_TIME ? INTL_FORMAT_TIME
        : intl_temporal_has_time(kind)                          ? INTL_FORMAT_ANY
                                                                : INTL_FORMAT_DATE;
    IntlFormatRead read = { .own_zone = kind == INTL_TEMPORAL_ZONED_DATE_TIME ? temporal.zone : NULL };
    IntlFormatDate asked, adapted;
    int64_t zone;
    if (!intl_format_read_date(ctx, lk_decode(locales), lk_decode(options), required, 0, &asked, &zone, &read)
        || !intl_temporal_adapt(ctx, kind, &temporal, &asked, true, &adapted, &zone))
        return LK_EMPTY;
    return intl_object_give(ctx, intl_format_date(ctx, &adapted, temporal.ms, zone));
}

#undef INTL_TEMPORAL_NO_FIELDS
#undef INTL_TEMPORAL_NO_ZONED
