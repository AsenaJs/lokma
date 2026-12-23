//! `Temporal.PlainDateTime`.

use bun_jsc::bindgen::{JsLocal, JsNewTarget, JsScope};
use bun_jsc::{JSGlobalObject, JSValue, JsClass, JsResult};
use temporal_rs::options::{DisplayCalendar, ToStringRoundingOptions, Unit};

use crate::convert::{self, lib, range_error, type_error};
use crate::from;
use crate::plain_date::same_calendar;
use crate::provider::Zones;
use crate::receiver::{calendar_getters, receiver, time_getters, value_of};

pub(crate) struct PlainDateTime(pub(crate) temporal_rs::PlainDateTime);

const DIFFERENCE: core::ops::RangeInclusive<Unit> = Unit::Nanosecond..=Unit::Year;

fn to_js(g: &JSGlobalObject, date_time: temporal_rs::PlainDateTime) -> JSValue {
    PlainDateTime(date_time).to_js(g)
}

fn overflow_of(g: &JSGlobalObject, options: JSValue) -> JsResult<temporal_rs::options::Overflow> {
    let options = convert::options(g, options)?;
    convert::overflow_option(g, options)
}

impl PlainDateTime {
    receiver!("PlainDateTime");
    value_of!("PlainDateTime");

    #[allow(clippy::too_many_arguments)]
    pub(crate) fn constructor<'a>(
        cx: &mut JsScope<'a>,
        new_target: JsNewTarget<'a, Self>,
        year: JsLocal<'a>,
        month: JsLocal<'a>,
        day: JsLocal<'a>,
        hour: JsLocal<'a>,
        minute: JsLocal<'a>,
        second: JsLocal<'a>,
        millisecond: JsLocal<'a>,
        microsecond: JsLocal<'a>,
        nanosecond: JsLocal<'a>,
        calendar: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let required = |value: JsLocal<'a>| {
            let number = value.to_js().to_number(g)?;
            if !number.is_finite() {
                return Err(range_error(
                    g,
                    format_args!("Temporal.PlainDateTime properties must be finite"),
                ));
            }
            Ok(number.trunc())
        };
        let (year, month, day) = (required(year)?, required(month)?, required(day)?);
        let time = [hour, minute, second, millisecond, microsecond, nanosecond];
        let time = crate::plain_time::numbers(g, time.map(JsLocal::to_js), "PlainDateTime")?;
        let calendar = convert::constructor_calendar(g, calendar.to_js())?;
        let (year, month, day) = convert::iso_date(g, year, month, day)?;
        let (hour, minute, second, millisecond, microsecond, nanosecond) =
            crate::plain_time::in_range(g, time)?;
        let date_time = lib(
            g,
            temporal_rs::PlainDateTime::try_new(
                year,
                month,
                day,
                hour,
                minute,
                second,
                millisecond,
                microsecond,
                nanosecond,
                calendar,
            ),
        )?;
        let structure = new_target.structure(cx)?;
        Ok(structure.create(&cx.heap, PlainDateTime(date_time)).to_js())
    }

    pub(crate) fn from<'a>(
        cx: &mut JsScope<'a>,
        item: JsLocal<'a>,
        options: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let date_time = from::date_time(g, item.to_js(), options.to_js())?;
        Ok(to_js(g, date_time))
    }

    pub(crate) fn compare<'a>(
        cx: &mut JsScope<'a>,
        one: JsLocal<'a>,
        two: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let one = from::date_time(g, one.to_js(), JSValue::UNDEFINED)?;
        let two = from::date_time(g, two.to_js(), JSValue::UNDEFINED)?;
        Ok(convert::number(one.compare_iso(&two) as i8))
    }

    pub(crate) fn add<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        duration: JsLocal<'a>,
        options: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let date_time = Self::this(g, this, "add")?.0.clone();
        let duration = from::duration(g, duration.to_js())?;
        let overflow = overflow_of(g, options.to_js())?;
        Ok(to_js(g, lib(g, date_time.add(&duration, Some(overflow)))?))
    }

    pub(crate) fn subtract<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        duration: JsLocal<'a>,
        options: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let date_time = Self::this(g, this, "subtract")?.0.clone();
        let duration = from::duration(g, duration.to_js())?;
        let overflow = overflow_of(g, options.to_js())?;
        Ok(to_js(g, lib(g, date_time.subtract(&duration, Some(overflow)))?))
    }

    pub(crate) fn until<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        other: JsLocal<'a>,
        options: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let date_time = Self::this(g, this, "until")?.0.clone();
        let other = from::date_time(g, other.to_js(), JSValue::UNDEFINED)?;
        same_calendar(g, date_time.calendar(), other.calendar())?;
        let settings = convert::difference_within(g, options.to_js(), DIFFERENCE)?;
        let duration = lib(g, date_time.until(&other, settings))?;
        Ok(crate::duration::Duration::new(duration).to_js(g))
    }

    pub(crate) fn since<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        other: JsLocal<'a>,
        options: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let date_time = Self::this(g, this, "since")?.0.clone();
        let other = from::date_time(g, other.to_js(), JSValue::UNDEFINED)?;
        same_calendar(g, date_time.calendar(), other.calendar())?;
        let settings = convert::difference_within(g, options.to_js(), DIFFERENCE)?;
        let duration = lib(g, date_time.since(&other, settings))?;
        Ok(crate::duration::Duration::new(duration).to_js(g))
    }

    pub(crate) fn with_fields<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        fields: JsLocal<'a>,
        options: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let date_time = Self::this(g, this, "with")?.0.clone();
        let fields = fields.to_js();
        convert::partial_object(g, fields, "PlainDateTime")?;
        let fields = from::read(g, fields, Some(date_time.calendar()), from::Wanted::DATE_TIME)?;
        if !fields.has_date() && !fields.has_time() {
            return Err(type_error(
                g,
                format_args!("Object must contain at least one Temporal date property"),
            ));
        }
        let overflow = overflow_of(g, options.to_js())?;
        fields.check_era(g)?;
        Ok(to_js(g, lib(g, date_time.with(fields.date_time(g, overflow)?, Some(overflow)))?))
    }

    pub(crate) fn with_calendar<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        calendar: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let date_time = Self::this(g, this, "withCalendar")?.0.clone();
        let calendar = convert::calendar_like(g, calendar.to_js())?;
        Ok(to_js(g, date_time.with_calendar(calendar)))
    }

    pub(crate) fn with_plain_time<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        time: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let date_time = Self::this(g, this, "withPlainTime")?.0.clone();
        let time = time.to_js();
        let time = if time.is_undefined() {
            None
        } else {
            Some(from::time(g, time, JSValue::UNDEFINED)?)
        };
        Ok(to_js(g, lib(g, date_time.with_time(time))?))
    }

    pub(crate) fn round<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        round_to: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let date_time = Self::this(g, this, "round")?.0.clone();
        let options = convert::rounding_options(
            g,
            round_to.to_js(),
            "Temporal.PlainDateTime.prototype.round",
            Unit::Day,
            None,
        )?;
        Ok(to_js(g, lib(g, date_time.round(options))?))
    }

    pub(crate) fn equals<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        other: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let date_time = Self::this(g, this, "equals")?.0.clone();
        let other = from::date_time(g, other.to_js(), JSValue::UNDEFINED)?;
        Ok(JSValue::js_boolean(
            date_time.compare_iso(&other).is_eq()
                && date_time.calendar().identifier() == other.calendar().identifier(),
        ))
    }

    pub(crate) fn to_plain_date<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let date = Self::this(g, this, "toPlainDate")?.0.to_plain_date();
        Ok(crate::plain_date::PlainDate(date).to_js(g))
    }

    pub(crate) fn to_plain_time<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let time = Self::this(g, this, "toPlainTime")?.0.to_plain_time();
        Ok(crate::plain_time::PlainTime(time).to_js(g))
    }

    pub(crate) fn to_zoned_date_time<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        time_zone: JsLocal<'a>,
        options: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let date_time = Self::this(g, this, "toZonedDateTime")?.0.clone();
        let time_zone = convert::time_zone(g, time_zone.to_js())?;
        let options = convert::options(g, options.to_js())?;
        let disambiguation = convert::disambiguation_option(g, options)?;
        let zoned = lib(
            g,
            date_time.to_zoned_date_time_with_provider(time_zone, disambiguation, &Zones),
        )?;
        Ok(crate::zoned_date_time::ZonedDateTime::new(zoned).to_js(g))
    }

    pub(crate) fn to_string<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        options: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let date_time = Self::this(g, this, "toString")?.0.clone();
        let options = convert::options(g, options.to_js())?;
        let display = convert::calendar_name_option(g, options)?;
        let precision = convert::fraction_digits_option(g, options)?;
        let rounding_mode = convert::rounding_mode_option(g, options)?;
        let smallest_unit =
            convert::unit_option(g, options, "smallestUnit", "smallestUnit is an invalid Temporal unit")?;
        convert::check_units(g, None, smallest_unit, Unit::Nanosecond..=Unit::Minute)?;
        let rounding = ToStringRoundingOptions { precision, smallest_unit, rounding_mode };
        convert::string(g, &lib(g, date_time.to_ixdtf_string(rounding, display))?)
    }

    pub(crate) fn to_json<'a>(this: JsLocal<'a>, cx: &mut JsScope<'a>) -> JsResult<JSValue> {
        let g = cx.global();
        let date_time = Self::this(g, this, "toJSON")?.0.clone();
        let text = lib(
            g,
            date_time.to_ixdtf_string(ToStringRoundingOptions::default(), DisplayCalendar::Auto),
        )?;
        convert::string(g, &text)
    }

    pub(crate) fn to_locale_string<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let date_time = Self::this(g, this, "toLocaleString")?.0.clone();
        let text = format!(
            "{}, {}",
            crate::plain_date::locale_date(&date_time.to_plain_date()),
            crate::format::time(date_time.hour(), date_time.minute(), date_time.second()),
        );
        convert::string(g, &text)
    }

    calendar_getters!();
    time_getters!();
}
