//! The abstract operations of the specification that read JavaScript values. Error texts are those of Bun.

use core::fmt::{Arguments, Write as _};

use bun_jsc::{JSGlobalObject, JSValue, JsError, JsResult};
use temporal_rs::error::ErrorKind;
use temporal_rs::options::{
    DifferenceSettings, Disambiguation, DisplayCalendar, OffsetDisambiguation, Overflow,
    RoundingIncrement, RoundingMode, Unit,
};
use temporal_rs::parsers::Precision;
use temporal_rs::{Calendar, TemporalError, TimeZone, UtcOffset};

use crate::provider::Zones;

unsafe extern "C" {
    fn Bun__Temporal__get(
        global: *mut JSGlobalObject,
        object: JSValue,
        name: *const u8,
        length: usize,
    ) -> JSValue;
    fn Bun__Temporal__toBigInt(global: *mut JSGlobalObject, value: JSValue) -> JSValue;
    fn Bun__Temporal__toPrimitiveString(global: *mut JSGlobalObject, value: JSValue) -> JSValue;
}

pub(crate) fn type_error(g: &JSGlobalObject, message: Arguments<'_>) -> JsError {
    g.throw_type_error(message)
}

pub(crate) fn range_error(g: &JSGlobalObject, message: Arguments<'_>) -> JsError {
    let error = g.create_range_error_instance(message);
    g.throw_value(error)
}

/// What the library says, in the words of Bun where the two mean the same.
pub(crate) fn lib<T>(g: &JSGlobalObject, result: Result<T, TemporalError>) -> JsResult<T> {
    result.map_err(|error| {
        let kind = error.kind();
        let message = match error.into_message() {
            "Date is not within ISO date time limits." => {
                "date time is out of range of ECMAScript representation"
            }
            "Instant nanoseconds are not within a valid epoch range."
            | "not a valid ISO date."
            | "epoch days exceed maximum range." => {
                "date time is out of range of ECMAScript representation"
            }
            "dividend is not divisible by roundingIncrement" => {
                "roundingIncrement does not divide evenly"
            }
            "Month code not in year." => "Invalid monthCode",
            "Month out of range." | "day value is not in a valid range." => {
                "date time is out of range of ECMAScript representation"
            }
            "Month does not match monthCode." | "Inconsistent month/monthCode." => {
                "month does not match monthCode"
            }
            "Month out of range" => "month is out of range for this calendar year",
            "Month code not in calendar." => "monthCode is not valid for this calendar",
            "Day out of range" => "Day is out of range for the given month in this calendar",
            "Inconsistent year." => "year is inconsistent with era and eraYear",
            "Exceeded valid range." => "YearMonth is not within representable range",
            "MonthCode was not valid for the current calendar." => {
                "month must be 1-12 for iso8601 calendar"
            }
            "Unknown era." => "era is not valid for this calendar",
            "Offsets could not be determined without disambiguation" => {
                "offset does not agree with timezone for the given date/time"
            }
            "Rejecting ambiguous time zones." if crate::provider::was_last_local_time_skipped() => {
                "nonexistent instant: local time does not exist in this time zone (DST gap)"
            }
            "Rejecting ambiguous time zones." => {
                "ambiguous instant: use a 'disambiguation' option to resolve"
            }
            "Calendar must be the same for operations involving two calendared types." => {
                "cannot compute difference between ZonedDateTimes with different calendars"
            }
            "Timezones must be the same if unit is a day unit." => {
                "cannot compute day-or-larger difference between ZonedDateTimes with different time zones"
            }
            "" => "date time is out of range of ECMAScript representation",
            message => message,
        };
        match kind {
            ErrorKind::Type => type_error(g, format_args!("{message}")),
            _ => range_error(g, format_args!("{message}")),
        }
    })
}

fn checked(g: &JSGlobalObject, value: JSValue) -> JsResult<JSValue> {
    if value.is_empty() {
        debug_assert!(g.has_exception());
        return Err(JsError::Thrown);
    }
    Ok(value)
}

/// `[[Get]]`, up the whole prototype chain. `object` is an object. The `unsafe` call borrows `name` and `object`, which
/// are live for its length, as the values of the two conversions below are.
pub(crate) fn get(g: &JSGlobalObject, object: JSValue, name: &str) -> JsResult<JSValue> {
    let value = unsafe { Bun__Temporal__get(g.as_ptr(), object, name.as_ptr(), name.len()) };
    checked(g, value)
}

pub(crate) fn to_big_int(g: &JSGlobalObject, value: JSValue) -> JsResult<JSValue> {
    let value = unsafe { Bun__Temporal__toBigInt(g.as_ptr(), value) };
    checked(g, value)
}

pub(crate) fn to_primitive_string(g: &JSGlobalObject, value: JSValue) -> JsResult<JSValue> {
    if !value.is_object() {
        return Ok(value);
    }
    let value = unsafe { Bun__Temporal__toPrimitiveString(g.as_ptr(), value) };
    checked(g, value)
}

/// A string that does not parse: it can name a calendar that there is none of.
pub(crate) fn unparsed(g: &JSGlobalObject, text: &[u8], message: &str) -> JsError {
    let mark: &[u8] = b"u-ca=";
    let named = bun_core::strings::index_of(text, mark).map(|at| &text[at + mark.len()..]);
    let named = named.and_then(|rest| Some(&rest[..bun_core::strings::index_of_char_usize(rest, b']')?]));
    match named {
        Some(id) if Calendar::try_from_utf8(id).is_err() => range_error(
            g,
            format_args!("'{}' is not a valid calendar identifier", lossy(id)),
        ),
        _ => range_error(g, format_args!("{message}")),
    }
}

/// `ToString`, as UTF-8.
pub(crate) fn text(g: &JSGlobalObject, value: JSValue) -> JsResult<Vec<u8>> {
    Ok(value.to_utf8(g)?.slice().to_vec())
}

pub(crate) fn lossy(text: &[u8]) -> std::borrow::Cow<'_, str> {
    String::from_utf8_lossy(text)
}

/// `GetOptionsObject`.
pub(crate) fn options(g: &JSGlobalObject, value: JSValue) -> JsResult<Option<JSValue>> {
    if value.is_undefined() {
        return Ok(None);
    }
    if value.is_object() {
        return Ok(Some(value));
    }
    Err(type_error(
        g,
        format_args!("options argument is not an object or undefined"),
    ))
}

fn property(g: &JSGlobalObject, options: Option<JSValue>, name: &str) -> JsResult<Option<JSValue>> {
    let Some(options) = options else {
        return Ok(None);
    };
    let value = get(g, options, name)?;
    Ok((!value.is_undefined()).then_some(value))
}

pub(crate) fn string_option(
    g: &JSGlobalObject,
    options: Option<JSValue>,
    name: &str,
) -> JsResult<Option<Vec<u8>>> {
    match property(g, options, name)? {
        Some(value) => Ok(Some(text(g, value)?)),
        None => Ok(None),
    }
}

pub(crate) fn overflow_option(
    g: &JSGlobalObject,
    options: Option<JSValue>,
) -> JsResult<Overflow> {
    match string_option(g, options, "overflow")?.as_deref() {
        None | Some(b"constrain") => Ok(Overflow::Constrain),
        Some(b"reject") => Ok(Overflow::Reject),
        Some(_) => Err(range_error(
            g,
            format_args!("overflow must be either \"constrain\" or \"reject\""),
        )),
    }
}

pub(crate) fn rounding_mode_option(
    g: &JSGlobalObject,
    options: Option<JSValue>,
) -> JsResult<Option<RoundingMode>> {
    let Some(mode) = string_option(g, options, "roundingMode")? else {
        return Ok(None);
    };
    Ok(Some(match &mode[..] {
        b"ceil" => RoundingMode::Ceil,
        b"floor" => RoundingMode::Floor,
        b"expand" => RoundingMode::Expand,
        b"trunc" => RoundingMode::Trunc,
        b"halfCeil" => RoundingMode::HalfCeil,
        b"halfFloor" => RoundingMode::HalfFloor,
        b"halfExpand" => RoundingMode::HalfExpand,
        b"halfTrunc" => RoundingMode::HalfTrunc,
        b"halfEven" => RoundingMode::HalfEven,
        _ => {
            return Err(range_error(
                g,
                format_args!(
                    "roundingMode must be \"ceil\", \"floor\", \"expand\", \"trunc\", \"halfCeil\", \"halfFloor\", \"halfExpand\", \"halfTrunc\", or \"halfEven\""
                ),
            ));
        }
    }))
}

pub(crate) fn rounding_increment_option(
    g: &JSGlobalObject,
    options: Option<JSValue>,
) -> JsResult<Option<RoundingIncrement>> {
    let Some(value) = property(g, options, "roundingIncrement")? else {
        return Ok(None);
    };
    let number = value.to_number(g)?.trunc();
    if !(1.0..=1e9).contains(&number) {
        return Err(range_error(
            g,
            format_args!("roundingIncrement must be in the range 1 to 10^9 inclusive"),
        ));
    }
    Ok(Some(lib(g, RoundingIncrement::try_new(number as u32))?))
}

pub(crate) fn unit_named(name: &[u8]) -> Option<Unit> {
    Some(match name {
        b"auto" => Unit::Auto,
        b"year" | b"years" => Unit::Year,
        b"month" | b"months" => Unit::Month,
        b"week" | b"weeks" => Unit::Week,
        b"day" | b"days" => Unit::Day,
        b"hour" | b"hours" => Unit::Hour,
        b"minute" | b"minutes" => Unit::Minute,
        b"second" | b"seconds" => Unit::Second,
        b"millisecond" | b"milliseconds" => Unit::Millisecond,
        b"microsecond" | b"microseconds" => Unit::Microsecond,
        b"nanosecond" | b"nanoseconds" => Unit::Nanosecond,
        _ => return None,
    })
}

pub(crate) fn unit_option(
    g: &JSGlobalObject,
    options: Option<JSValue>,
    name: &str,
    invalid: &str,
) -> JsResult<Option<Unit>> {
    let Some(value) = string_option(g, options, name)? else {
        return Ok(None);
    };
    match unit_named(&value) {
        Some(unit) => Ok(Some(unit)),
        None => Err(range_error(g, format_args!("{invalid}"))),
    }
}

pub(crate) fn fraction_digits_option(
    g: &JSGlobalObject,
    options: Option<JSValue>,
) -> JsResult<Precision> {
    let Some(value) = property(g, options, "fractionalSecondDigits")? else {
        return Ok(Precision::Auto);
    };
    if value.is_number() {
        let number = value.as_number().floor();
        if (0.0..=9.0).contains(&number) {
            return Ok(Precision::Digit(number as u8));
        }
        return Err(range_error(
            g,
            format_args!(
                "fractionalSecondDigits must be 'auto' or 0 through 9, not {}",
                lossy(&text(g, value)?)
            ),
        ));
    }
    let given = text(g, value)?;
    if given == b"auto" {
        return Ok(Precision::Auto);
    }
    Err(range_error(
        g,
        format_args!(
            "fractionalSecondDigits must be 'auto' or 0 through 9, not {}",
            lossy(&given)
        ),
    ))
}

pub(crate) fn calendar_name_option(
    g: &JSGlobalObject,
    options: Option<JSValue>,
) -> JsResult<DisplayCalendar> {
    match string_option(g, options, "calendarName")?.as_deref() {
        None | Some(b"auto") => Ok(DisplayCalendar::Auto),
        Some(b"always") => Ok(DisplayCalendar::Always),
        Some(b"never") => Ok(DisplayCalendar::Never),
        Some(b"critical") => Ok(DisplayCalendar::Critical),
        Some(_) => Err(range_error(
            g,
            format_args!("calendarName must be \"auto\", \"always\", \"never\", or \"critical\""),
        )),
    }
}

/// The options of `until` and `since`, read in the order of the specification.
pub(crate) fn difference_settings(
    g: &JSGlobalObject,
    value: JSValue,
) -> JsResult<DifferenceSettings> {
    let options = options(g, value)?;
    let mut settings = DifferenceSettings::default();
    settings.largest_unit = unit_option(g, options, "largestUnit", "invalid Temporal unit")?;
    settings.increment = rounding_increment_option(g, options)?;
    settings.rounding_mode = rounding_mode_option(g, options)?;
    settings.smallest_unit = unit_option(g, options, "smallestUnit", "invalid Temporal unit")?;
    Ok(settings)
}

/// The argument of `round`: a unit, or an object of options. `method` is `Temporal.Instant.prototype.round`.
pub(crate) enum RoundTo {
    Unit(Unit),
    Options(JSValue),
}

pub(crate) fn round_to(g: &JSGlobalObject, value: JSValue, method: &str) -> JsResult<RoundTo> {
    if value.is_undefined() {
        return Err(type_error(
            g,
            format_args!("{method} requires a roundTo option"),
        ));
    }
    if value.is_string() {
        let name = text(g, value)?;
        return match unit_named(&name) {
            Some(unit) => Ok(RoundTo::Unit(unit)),
            None => Err(range_error(
                g,
                format_args!("smallestUnit is an invalid Temporal unit"),
            )),
        };
    }
    match options(g, value)? {
        Some(object) => Ok(RoundTo::Options(object)),
        None => Err(type_error(
            g,
            format_args!("{method} requires a roundTo option"),
        )),
    }
}

/// `ToIntegerWithTruncation`. `what` is `year property`.
pub(crate) fn truncated(g: &JSGlobalObject, value: JSValue, what: &str) -> JsResult<f64> {
    let number = value.to_number(g)?;
    if !number.is_finite() {
        return Err(range_error(g, format_args!("{what} must be finite")));
    }
    Ok(number.trunc())
}

/// `ToPositiveIntegerWithTruncation`.
pub(crate) fn positive(g: &JSGlobalObject, value: JSValue, what: &str) -> JsResult<f64> {
    let number = value.to_number(g)?.trunc();
    if !number.is_finite() || number <= 0.0 {
        return Err(range_error(
            g,
            format_args!("{what} must be positive and finite"),
        ));
    }
    Ok(number)
}

pub(crate) fn clamp_i32(number: f64) -> i32 {
    number.clamp(f64::from(i32::MIN), f64::from(i32::MAX)) as i32
}

pub(crate) fn clamp_u8(number: f64) -> u8 {
    number.clamp(0.0, f64::from(u8::MAX)) as u8
}

pub(crate) fn clamp_u16(number: f64) -> u16 {
    number.clamp(0.0, f64::from(u16::MAX)) as u16
}

/// An argument of a constructor: a whole number from `range`, or else `name` is out of range.
pub(crate) fn part(
    g: &JSGlobalObject,
    value: f64,
    range: core::ops::RangeInclusive<f64>,
    name: &str,
) -> JsResult<f64> {
    if range.contains(&value) {
        return Ok(value);
    }
    Err(range_error(g, format_args!("{name} is out of range")))
}

/// The calendar in the slot of an object of `Temporal`.
pub(crate) fn calendar_slot(value: JSValue) -> Option<Calendar> {
    if let Some(date) = value.as_class_ref::<crate::plain_date::PlainDate>() {
        return Some(date.0.calendar().clone());
    }
    if let Some(date_time) = value.as_class_ref::<crate::plain_date_time::PlainDateTime>() {
        return Some(date_time.0.calendar().clone());
    }
    if let Some(zoned) = value.as_class_ref::<crate::zoned_date_time::ZonedDateTime>() {
        return Some(zoned.0.calendar().clone());
    }
    if let Some(year_month) = value.as_class_ref::<crate::plain_year_month::PlainYearMonth>() {
        return Some(year_month.0.calendar().clone());
    }
    if let Some(month_day) = value.as_class_ref::<crate::plain_month_day::PlainMonthDay>() {
        return Some(month_day.0.calendar().clone());
    }
    None
}

/// The calendar of a string that names one, or of a date, time or instant that has one as annotation.
fn calendar_of_text(value: &[u8]) -> Option<Calendar> {
    if let Ok(calendar) = Calendar::try_from_utf8(value) {
        return Some(calendar);
    }
    if let Ok(date_time) = temporal_rs::PlainDateTime::from_utf8(value) {
        return Some(date_time.calendar().clone());
    }
    if let Ok(date) = temporal_rs::PlainDate::from_utf8(value) {
        return Some(date.calendar().clone());
    }
    if let Ok(year_month) = temporal_rs::PlainYearMonth::from_utf8(value) {
        return Some(year_month.calendar().clone());
    }
    if let Ok(month_day) = temporal_rs::PlainMonthDay::from_utf8(value) {
        return Some(month_day.calendar().clone());
    }
    if temporal_rs::PlainTime::from_utf8(value).is_err()
        && temporal_rs::Instant::from_utf8(value).is_err()
    {
        return None;
    }
    core::str::from_utf8(value).ok()?.parse().ok()
}

/// `ToTemporalCalendarIdentifier`.
pub(crate) fn calendar_like(g: &JSGlobalObject, value: JSValue) -> JsResult<Calendar> {
    if let Some(calendar) = calendar_slot(value) {
        return Ok(calendar);
    }
    if !value.is_string() {
        return Err(type_error(
            g,
            format_args!("calendar must be a string or Temporal object"),
        ));
    }
    let id = text(g, value)?;
    match calendar_of_text(&id) {
        Some(calendar) => Ok(calendar),
        None => {
            let message = format!("'{}' is not a valid calendar identifier", lossy(&id));
            Err(unparsed(g, &id, &message))
        }
    }
}

/// The calendar argument of a constructor, which is an identifier and nothing else.
pub(crate) fn constructor_calendar(g: &JSGlobalObject, value: JSValue) -> JsResult<Calendar> {
    if value.is_undefined() {
        return Ok(Calendar::default());
    }
    if !value.is_string() {
        return Err(type_error(g, format_args!("calendarId must be a string")));
    }
    let id = text(g, value)?;
    Calendar::try_from_utf8(&id).or_else(|_| Err(range_error(g, format_args!("invalid calendar ID"))))
}

/// `GetTemporalCalendarIdentifierWithISODefault`.
pub(crate) fn calendar_of(g: &JSGlobalObject, item: JSValue) -> JsResult<Calendar> {
    if let Some(calendar) = calendar_slot(item) {
        return Ok(calendar);
    }
    let value = get(g, item, "calendar")?;
    if value.is_undefined() {
        return Ok(Calendar::default());
    }
    calendar_like(g, value)
}

/// `ToTemporalTimeZoneIdentifier`.
pub(crate) fn time_zone(g: &JSGlobalObject, value: JSValue) -> JsResult<TimeZone> {
    if let Some(zoned) = value.as_class_ref::<crate::zoned_date_time::ZonedDateTime>() {
        return Ok(*zoned.0.time_zone());
    }
    if !value.is_string() {
        return Err(type_error(
            g,
            format_args!("time zone must be a string or ZonedDateTime"),
        ));
    }
    let id = text(g, value)?;
    core::str::from_utf8(&id)
        .ok()
        .and_then(|id| TimeZone::try_from_str_with_provider(id, &Zones).ok())
        .ok_or_else(|| {
            range_error(
                g,
                format_args!("'{}' is not a valid time zone identifier", lossy(&id)),
            )
        })
}

/// `GetTemporalDisambiguationOption`.
pub(crate) fn disambiguation_option(
    g: &JSGlobalObject,
    options: Option<JSValue>,
) -> JsResult<Disambiguation> {
    match string_option(g, options, "disambiguation")?.as_deref() {
        None | Some(b"compatible") => Ok(Disambiguation::Compatible),
        Some(b"earlier") => Ok(Disambiguation::Earlier),
        Some(b"later") => Ok(Disambiguation::Later),
        Some(b"reject") => Ok(Disambiguation::Reject),
        Some(_) => Err(range_error(
            g,
            format_args!(
                "disambiguation must be one of \"compatible\", \"earlier\", \"later\", or \"reject\""
            ),
        )),
    }
}

/// `GetTemporalOffsetOption`.
pub(crate) fn offset_option(
    g: &JSGlobalObject,
    options: Option<JSValue>,
    fallback: OffsetDisambiguation,
) -> JsResult<OffsetDisambiguation> {
    match string_option(g, options, "offset")?.as_deref() {
        None => Ok(fallback),
        Some(b"use") => Ok(OffsetDisambiguation::Use),
        Some(b"prefer") => Ok(OffsetDisambiguation::Prefer),
        Some(b"ignore") => Ok(OffsetDisambiguation::Ignore),
        Some(b"reject") => Ok(OffsetDisambiguation::Reject),
        Some(_) => Err(range_error(
            g,
            format_args!("offset must be one of \"use\", \"prefer\", \"ignore\", or \"reject\""),
        )),
    }
}

/// `ToOffsetString`.
pub(crate) fn offset_string(g: &JSGlobalObject, value: JSValue) -> JsResult<UtcOffset> {
    let value = to_primitive_string(g, value)?;
    if !value.is_string() {
        return Err(type_error(g, format_args!("offset must be a string")));
    }
    let given = text(g, value)?;
    UtcOffset::from_utf8(&given).or_else(|_| {
        Err(range_error(
            g,
            format_args!("'{}' is not a valid UTC offset string", lossy(&given)),
        ))
    })
}

/// The value of a BigInt of JavaScript with these decimal digits.
pub(crate) fn big_int(g: &JSGlobalObject, value: i128) -> JsResult<JSValue> {
    let mut digits = String::new();
    let _ = write!(digits, "{value}");
    match JSValue::big_int_from_decimal(g, digits.as_bytes())? {
        Some(value) => Ok(value),
        None => Ok(JSValue::UNDEFINED),
    }
}

pub(crate) fn string(g: &JSGlobalObject, value: &str) -> JsResult<JSValue> {
    bun_jsc::bun_string_jsc::create_utf8_for_js(g, value.as_bytes())
}

pub(crate) fn number(value: impl Into<f64>) -> JSValue {
    JSValue::js_number(value.into())
}

/// The units that `until`, `since` and `round` of one class take.
pub(crate) fn check_units(
    g: &JSGlobalObject,
    largest: Option<Unit>,
    smallest: Option<Unit>,
    allowed: core::ops::RangeInclusive<Unit>,
) -> JsResult<()> {
    if largest.is_some_and(|unit| unit != Unit::Auto && !allowed.contains(&unit)) {
        return Err(range_error(g, format_args!("largestUnit is a disallowed unit")));
    }
    if smallest.is_some_and(|unit| !allowed.contains(&unit)) {
        return Err(range_error(g, format_args!("smallestUnit is a disallowed unit")));
    }
    match (largest, smallest) {
        (Some(largest), Some(smallest)) if largest != Unit::Auto && smallest > largest => Err(
            range_error(g, format_args!("smallestUnit must be smaller than largestUnit")),
        ),
        _ => Ok(()),
    }
}

/// The settings of `until` and `since` of a class that takes the units in `allowed`.
pub(crate) fn difference_within(
    g: &JSGlobalObject,
    value: JSValue,
    allowed: core::ops::RangeInclusive<Unit>,
) -> JsResult<DifferenceSettings> {
    let settings = difference_settings(g, value)?;
    check_units(g, settings.largest_unit, settings.smallest_unit, allowed)?;
    Ok(settings)
}

fn nanoseconds_in(unit: Unit) -> u64 {
    match unit {
        Unit::Microsecond => 1_000,
        Unit::Millisecond => 1_000_000,
        Unit::Second => 1_000_000_000,
        Unit::Minute => 60_000_000_000,
        Unit::Hour => 3_600_000_000_000,
        Unit::Day => 86_400_000_000_000,
        _ => 1,
    }
}

/// The options of `round` of an object that stands for a point or a time. `whole` is what the increment has to divide,
/// in nanoseconds; `None`: the next larger unit, which the increment may not reach.
pub(crate) fn rounding_options(
    g: &JSGlobalObject,
    value: JSValue,
    method: &str,
    largest_allowed: Unit,
    whole: Option<u64>,
) -> JsResult<temporal_rs::options::RoundingOptions> {
    let mut rounding = temporal_rs::options::RoundingOptions::default();
    match round_to(g, value, method)? {
        RoundTo::Unit(unit) => rounding.smallest_unit = Some(unit),
        RoundTo::Options(object) => {
            let options = Some(object);
            rounding.increment = rounding_increment_option(g, options)?;
            rounding.rounding_mode = rounding_mode_option(g, options)?;
            rounding.smallest_unit =
                unit_option(g, options, "smallestUnit", "smallestUnit is an invalid Temporal unit")?;
        }
    }
    let Some(smallest) = rounding.smallest_unit else {
        return Err(range_error(g, format_args!("'smallestUnit' option is required")));
    };
    check_units(g, None, Some(smallest), Unit::Nanosecond..=largest_allowed)?;
    let increment = u64::from(rounding.increment.map_or(1, |increment| increment.get()));
    let (divides, limit) = match (smallest, whole) {
        (Unit::Day, _) => (true, increment == 1),
        (_, Some(whole)) => {
            let units = whole / nanoseconds_in(smallest);
            (units % increment == 0, increment <= units)
        }
        (_, None) => {
            let next = match smallest {
                Unit::Hour => 24,
                Unit::Minute | Unit::Second => 60,
                _ => 1000,
            };
            (next % increment == 0, increment < next)
        }
    };
    if !limit {
        return Err(range_error(g, format_args!("rounding increment is out of range")));
    }
    if !divides {
        return Err(range_error(g, format_args!("roundingIncrement does not divide evenly")));
    }
    Ok(rounding)
}

/// What `with` takes: an object with fields, which is no object of `Temporal` and names no calendar and no zone.
pub(crate) fn partial_object(g: &JSGlobalObject, value: JSValue, class: &str) -> JsResult<()> {
    partial_object_or(
        g,
        value,
        format_args!(
            "First argument to Temporal.{class}.prototype.with must be a partial Temporal object"
        ),
    )
}

/// [`partial_object`] with the message of the caller.
pub(crate) fn partial_object_or(
    g: &JSGlobalObject,
    value: JSValue,
    message: Arguments<'_>,
) -> JsResult<()> {
    let refused = || type_error(g, message);
    if !value.is_object()
        || calendar_slot(value).is_some()
        || value.as_class_ref::<crate::plain_time::PlainTime>().is_some()
    {
        return Err(refused());
    }
    for name in ["calendar", "timeZone"] {
        if !get(g, value, name)?.is_undefined() {
            return Err(refused());
        }
    }
    Ok(())
}

/// The argument of a constructor that may be left out, as a whole number.
pub(crate) fn argument(g: &JSGlobalObject, value: JSValue, class: &str) -> JsResult<f64> {
    if value.is_undefined() {
        return Ok(0.0);
    }
    let number = value.to_number(g)?;
    if !number.is_finite() {
        return Err(range_error(
            g,
            format_args!("Temporal.{class} properties must be finite"),
        ));
    }
    Ok(number.trunc())
}

/// Year, month and day of a constructor, in the proleptic Gregorian calendar.
pub(crate) fn iso_date(
    g: &JSGlobalObject,
    year: f64,
    month: f64,
    day: f64,
) -> JsResult<(i32, u8, u8)> {
    let year = part(g, year, -275_760.0..=275_760.0, "year")? as i32;
    let month = part(g, month, 1.0..=12.0, "month")? as u8;
    let leap = year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
    let days = match month {
        2 => 28 + u8::from(leap),
        4 | 6 | 9 | 11 => 30,
        _ => 31,
    };
    let day = part(g, day, 1.0..=f64::from(days), "day")? as u8;
    Ok((year, month, day))
}
