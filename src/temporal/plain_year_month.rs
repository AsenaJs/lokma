//! `Temporal.PlainYearMonth`.

use bun_jsc::bindgen::{JsLocal, JsNewTarget, JsScope};
use bun_jsc::{JSGlobalObject, JSValue, JsClass, JsResult};
use temporal_rs::fields::CalendarFields;
use temporal_rs::options::{DisplayCalendar, Unit};

use crate::convert::{self, lib, range_error, type_error};
use crate::from;
use crate::receiver::{getters, receiver, value_of};

pub(crate) struct PlainYearMonth(pub(crate) temporal_rs::PlainYearMonth);

const DIFFERENCE: core::ops::RangeInclusive<Unit> = Unit::Month..=Unit::Year;

fn to_js(g: &JSGlobalObject, year_month: temporal_rs::PlainYearMonth) -> JSValue {
    PlainYearMonth(year_month).to_js(g)
}

pub(crate) fn out_of_range(g: &JSGlobalObject) -> bun_jsc::JsError {
    range_error(
        g,
        format_args!("PlainYearMonth is out of range of ECMAScript representation"),
    )
}

fn difference_to(
    g: &JSGlobalObject,
    year_month: &temporal_rs::PlainYearMonth,
    other: JSValue,
    options: JSValue,
) -> JsResult<(temporal_rs::PlainYearMonth, temporal_rs::options::DifferenceSettings)> {
    let other = from::year_month(g, other, JSValue::UNDEFINED)?;
    if year_month.calendar().identifier() != other.calendar().identifier() {
        return Err(range_error(
            g,
            format_args!("cannot compute difference between year-months with different calendars"),
        ));
    }
    let settings = convert::difference_settings(g, options)?;
    if settings.smallest_unit.is_some_and(|unit| !DIFFERENCE.contains(&unit)) {
        return Err(range_error(
            g,
            format_args!("smallestUnit must be one of year, years, month, months"),
        ));
    }
    if settings.largest_unit.is_some_and(|unit| unit != Unit::Auto && unit < Unit::Month) {
        return Err(range_error(
            g,
            format_args!("smallestUnit must be smaller than largestUnit"),
        ));
    }
    convert::check_units(g, settings.largest_unit, settings.smallest_unit, DIFFERENCE)?;
    Ok((other, settings))
}

fn arithmetic<'a>(
    g: &JSGlobalObject,
    duration: JSValue,
    options: JSValue,
) -> JsResult<(temporal_rs::Duration, temporal_rs::options::Overflow)> {
    let duration = from::duration(g, duration)?;
    let options = convert::options(g, options)?;
    let overflow = convert::overflow_option(g, options)?;
    if duration.weeks() != 0
        || duration.days() != 0
        || duration.hours() != 0
        || duration.minutes() != 0
        || duration.seconds() != 0
        || duration.milliseconds() != 0
        || duration.microseconds() != 0
        || duration.nanoseconds() != 0
    {
        return Err(range_error(
            g,
            format_args!("Duration must not have units below months for PlainYearMonth arithmetic"),
        ));
    }
    Ok((duration, overflow))
}

impl PlainYearMonth {
    receiver!("PlainYearMonth");
    value_of!("PlainYearMonth");

    pub(crate) fn constructor<'a>(
        cx: &mut JsScope<'a>,
        new_target: JsNewTarget<'a, Self>,
        year: JsLocal<'a>,
        month: JsLocal<'a>,
        calendar: JsLocal<'a>,
        reference_day: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let year = convert::truncated(g, year.to_js(), "Temporal.PlainYearMonth year property")?;
        let month = convert::truncated(g, month.to_js(), "Temporal.PlainYearMonth month property")?;
        let calendar = convert::constructor_calendar(g, calendar.to_js())?;
        let reference_day = reference_day.to_js();
        let day = if reference_day.is_undefined() {
            1.0
        } else {
            convert::truncated(g, reference_day, "Temporal.PlainYearMonth day property")?
        };
        let year = convert::part(g, year, -275_760.0..=275_760.0, "year")? as i32;
        let invalid = || {
            range_error(g, format_args!("Temporal.PlainYearMonth: not a valid ISO date"))
        };
        if !(1.0..=12.0).contains(&month) || !(1.0..=31.0).contains(&day) {
            return Err(invalid());
        }
        let year_month = temporal_rs::PlainYearMonth::new_with_overflow(
            year,
            month as u8,
            Some(day as u8),
            calendar,
            temporal_rs::options::Overflow::Reject,
        )
        .map_err(|error| match error.into_message() {
            "Exceeded valid range." => out_of_range(g),
            _ => invalid(),
        })?;
        let structure = new_target.structure(cx)?;
        Ok(structure.create(&cx.heap, PlainYearMonth(year_month)).to_js())
    }

    pub(crate) fn from<'a>(
        cx: &mut JsScope<'a>,
        item: JsLocal<'a>,
        options: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let year_month = from::year_month(g, item.to_js(), options.to_js())?;
        Ok(to_js(g, year_month))
    }

    pub(crate) fn compare<'a>(
        cx: &mut JsScope<'a>,
        one: JsLocal<'a>,
        two: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let one = from::year_month(g, one.to_js(), JSValue::UNDEFINED)?;
        let two = from::year_month(g, two.to_js(), JSValue::UNDEFINED)?;
        Ok(convert::number(one.compare_iso(&two) as i8))
    }

    pub(crate) fn add<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        duration: JsLocal<'a>,
        options: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let year_month = Self::this(g, this, "add")?.0.clone();
        let (duration, overflow) = arithmetic(g, duration.to_js(), options.to_js())?;
        Ok(to_js(g, lib(g, year_month.add(&duration, overflow))?))
    }

    pub(crate) fn subtract<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        duration: JsLocal<'a>,
        options: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let year_month = Self::this(g, this, "subtract")?.0.clone();
        let (duration, overflow) = arithmetic(g, duration.to_js(), options.to_js())?;
        Ok(to_js(g, lib(g, year_month.subtract(&duration, overflow))?))
    }

    pub(crate) fn until<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        other: JsLocal<'a>,
        options: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let year_month = Self::this(g, this, "until")?.0.clone();
        let (other, settings) = difference_to(g, &year_month, other.to_js(), options.to_js())?;
        let duration = lib(g, year_month.until(&other, settings))?;
        Ok(crate::duration::Duration::new(duration).to_js(g))
    }

    pub(crate) fn since<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        other: JsLocal<'a>,
        options: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let year_month = Self::this(g, this, "since")?.0.clone();
        let (other, settings) = difference_to(g, &year_month, other.to_js(), options.to_js())?;
        let duration = lib(g, year_month.since(&other, settings))?;
        Ok(crate::duration::Duration::new(duration).to_js(g))
    }

    pub(crate) fn to_plain_date<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        item: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let year_month = Self::this(g, this, "toPlainDate")?.0.clone();
        let item = item.to_js();
        if !item.is_object() {
            return Err(type_error(
                g,
                format_args!("Temporal.PlainYearMonth.prototype.toPlainDate: item is not an object"),
            ));
        }
        let fields = from::read(g, item, Some(year_month.calendar()), from::Wanted::DAY)?;
        if !fields.has_date() {
            return Err(type_error(
                g,
                format_args!(
                    "Temporal.PlainYearMonth.prototype.toPlainDate: item does not have a day field"
                ),
            ));
        }
        let day: CalendarFields = fields.date();
        let date = lib(g, year_month.to_plain_date(Some(day)))?;
        Ok(crate::plain_date::PlainDate(date).to_js(g))
    }

    pub(crate) fn with_fields<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        fields: JsLocal<'a>,
        options: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let year_month = Self::this(g, this, "with")?.0.clone();
        let fields = fields.to_js();
        convert::partial_object(g, fields, "PlainYearMonth")?;
        let fields =
            from::read(g, fields, Some(year_month.calendar()), from::Wanted::YEAR_MONTH)?;
        if !fields.has_date() {
            return Err(type_error(
                g,
                format_args!("Object must contain at least one Temporal date property"),
            ));
        }
        let options = convert::options(g, options.to_js())?;
        let overflow = convert::overflow_option(g, options)?;
        fields.check_era(g)?;
        Ok(to_js(g, lib(g, year_month.with(fields.year_month(), Some(overflow)))?))
    }

    pub(crate) fn equals<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        other: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let year_month = Self::this(g, this, "equals")?.0.clone();
        let other = from::year_month(g, other.to_js(), JSValue::UNDEFINED)?;
        Ok(JSValue::js_boolean(
            year_month.compare_iso(&other).is_eq()
                && year_month.calendar().identifier() == other.calendar().identifier(),
        ))
    }

    pub(crate) fn to_string<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        options: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let year_month = Self::this(g, this, "toString")?.0.clone();
        let options = convert::options(g, options.to_js())?;
        let display = convert::calendar_name_option(g, options)?;
        convert::string(g, &year_month.to_ixdtf_string(display))
    }

    pub(crate) fn to_json<'a>(this: JsLocal<'a>, cx: &mut JsScope<'a>) -> JsResult<JSValue> {
        let g = cx.global();
        let year_month = Self::this(g, this, "toJSON")?.0.clone();
        convert::string(g, &year_month.to_ixdtf_string(DisplayCalendar::Auto))
    }

    pub(crate) fn to_locale_string<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        locales: JsLocal<'a>,
        options: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        Self::this(g, this, "toLocaleString")?;
        crate::locale::to_locale_string(g, this.to_js(), locales.to_js(), options.to_js())
    }

    getters! {
        get_calendar_id "calendarId" |date, g| convert::string(g, date.calendar().identifier())?;
        get_year "year" |date, _g| convert::number(date.year());
        get_month "month" |date, _g| convert::number(date.month());
        get_month_code "monthCode" |date, g| convert::string(g, date.month_code().as_str())?;
        get_days_in_month "daysInMonth" |date, _g| convert::number(date.days_in_month());
        get_days_in_year "daysInYear" |date, _g| convert::number(date.days_in_year());
        get_months_in_year "monthsInYear" |date, _g| convert::number(date.months_in_year());
        get_in_leap_year "inLeapYear" |date, _g| JSValue::js_boolean(date.in_leap_year());
        get_era "era" |date, g| match date.era() {
            Some(era) => convert::string(g, era.as_str())?,
            None => JSValue::UNDEFINED,
        };
        get_era_year "eraYear" |date, _g| date.era_year().map_or(JSValue::UNDEFINED, convert::number);
    }
}
