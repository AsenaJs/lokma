//! `Temporal.PlainDate`.

use bun_jsc::bindgen::{JsLocal, JsNewTarget, JsScope};
use bun_jsc::{JSGlobalObject, JSValue, JsClass, JsResult};
use temporal_rs::options::{DisplayCalendar, Unit};
use temporal_rs::Calendar;

use crate::convert::{self, lib, range_error, type_error};
use crate::from;
use crate::provider::Zones;
use crate::receiver::{calendar_getters, receiver, value_of};

pub(crate) struct PlainDate(pub(crate) temporal_rs::PlainDate);

const DIFFERENCE: core::ops::RangeInclusive<Unit> = Unit::Day..=Unit::Year;

fn to_js(g: &JSGlobalObject, date: temporal_rs::PlainDate) -> JSValue {
    PlainDate(date).to_js(g)
}

pub(crate) fn same_calendar(
    g: &JSGlobalObject,
    one: &Calendar,
    two: &Calendar,
) -> JsResult<()> {
    if one.identifier() != two.identifier() {
        return Err(range_error(
            g,
            format_args!("cannot compute difference between dates with different calendars"),
        ));
    }
    Ok(())
}

pub(crate) fn locale_date(date: &temporal_rs::PlainDate) -> String {
    let iso = date.with_calendar(Calendar::default());
    crate::format::date(iso.year(), iso.month(), iso.day())
}

impl PlainDate {
    receiver!("PlainDate");
    value_of!("PlainDate");

    pub(crate) fn constructor<'a>(
        cx: &mut JsScope<'a>,
        new_target: JsNewTarget<'a, Self>,
        year: JsLocal<'a>,
        month: JsLocal<'a>,
        day: JsLocal<'a>,
        calendar: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let given = [year, month, day, calendar].map(JsLocal::to_js);
        let count = given
            .iter()
            .rposition(|value| !value.is_undefined())
            .map_or(0, |last| last + 1);
        let number = |index: usize, name: &str| {
            if index < count {
                convert::truncated(g, given[index], name)
            } else {
                Ok(0.0)
            }
        };
        let year = number(0, "Temporal.PlainDate year property")?;
        let month = number(1, "Temporal.PlainDate month property")?;
        let day = number(2, "Temporal.PlainDate day property")?;
        let calendar = convert::constructor_calendar(g, given[3])?;
        let (year, month, day) = convert::iso_date(g, year, month, day)?;
        let date = lib(g, temporal_rs::PlainDate::try_new(year, month, day, calendar))?;
        let structure = new_target.structure(cx)?;
        Ok(structure.create(&cx.heap, PlainDate(date)).to_js())
    }

    pub(crate) fn from<'a>(
        cx: &mut JsScope<'a>,
        item: JsLocal<'a>,
        options: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let date = from::date(g, item.to_js(), options.to_js())?;
        Ok(to_js(g, date))
    }

    pub(crate) fn compare<'a>(
        cx: &mut JsScope<'a>,
        one: JsLocal<'a>,
        two: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let one = from::date(g, one.to_js(), JSValue::UNDEFINED)?;
        let two = from::date(g, two.to_js(), JSValue::UNDEFINED)?;
        Ok(convert::number(one.compare_iso(&two) as i8))
    }

    pub(crate) fn with_calendar<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        calendar: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let date = Self::this(g, this, "withCalendar")?.0.clone();
        let calendar = convert::calendar_like(g, calendar.to_js())?;
        Ok(to_js(g, date.with_calendar(calendar)))
    }

    pub(crate) fn add<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        duration: JsLocal<'a>,
        options: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let date = Self::this(g, this, "add")?.0.clone();
        let duration = from::duration(g, duration.to_js())?;
        let options = convert::options(g, options.to_js())?;
        let overflow = convert::overflow_option(g, options)?;
        Ok(to_js(g, lib(g, date.add(&duration, Some(overflow)))?))
    }

    pub(crate) fn subtract<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        duration: JsLocal<'a>,
        options: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let date = Self::this(g, this, "subtract")?.0.clone();
        let duration = from::duration(g, duration.to_js())?;
        let options = convert::options(g, options.to_js())?;
        let overflow = convert::overflow_option(g, options)?;
        Ok(to_js(g, lib(g, date.subtract(&duration, Some(overflow)))?))
    }

    pub(crate) fn with_fields<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        fields: JsLocal<'a>,
        options: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let date = Self::this(g, this, "with")?.0.clone();
        let fields = fields.to_js();
        convert::partial_object(g, fields, "PlainDate")?;
        let fields = from::read(g, fields, Some(date.calendar()), from::Wanted::DATE)?;
        if !fields.has_date() {
            return Err(type_error(
                g,
                format_args!("Object must contain at least one Temporal date property"),
            ));
        }
        let options = convert::options(g, options.to_js())?;
        let overflow = convert::overflow_option(g, options)?;
        fields.check_era(g)?;
        Ok(to_js(g, lib(g, date.with(fields.date(), Some(overflow)))?))
    }

    pub(crate) fn until<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        other: JsLocal<'a>,
        options: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let date = Self::this(g, this, "until")?.0.clone();
        let other = from::date(g, other.to_js(), JSValue::UNDEFINED)?;
        same_calendar(g, date.calendar(), other.calendar())?;
        let settings = convert::difference_within(g, options.to_js(), DIFFERENCE)?;
        let duration = lib(g, date.until(&other, settings))?;
        Ok(crate::duration::Duration::new(duration).to_js(g))
    }

    pub(crate) fn since<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        other: JsLocal<'a>,
        options: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let date = Self::this(g, this, "since")?.0.clone();
        let other = from::date(g, other.to_js(), JSValue::UNDEFINED)?;
        same_calendar(g, date.calendar(), other.calendar())?;
        let settings = convert::difference_within(g, options.to_js(), DIFFERENCE)?;
        let duration = lib(g, date.since(&other, settings))?;
        Ok(crate::duration::Duration::new(duration).to_js(g))
    }

    pub(crate) fn equals<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        other: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let date = Self::this(g, this, "equals")?.0.clone();
        let other = from::date(g, other.to_js(), JSValue::UNDEFINED)?;
        Ok(JSValue::js_boolean(
            date.compare_iso(&other).is_eq()
                && date.calendar().identifier() == other.calendar().identifier(),
        ))
    }

    pub(crate) fn to_plain_date_time<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        time: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let date = Self::this(g, this, "toPlainDateTime")?.0.clone();
        let time = time.to_js();
        let time = if time.is_undefined() {
            None
        } else {
            Some(from::time(g, time, JSValue::UNDEFINED)?)
        };
        let date_time = lib(g, date.to_plain_date_time(time))?;
        Ok(crate::plain_date_time::PlainDateTime(date_time).to_js(g))
    }

    pub(crate) fn to_string<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        options: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let date = Self::this(g, this, "toString")?.0.clone();
        let options = convert::options(g, options.to_js())?;
        let display = convert::calendar_name_option(g, options)?;
        convert::string(g, &date.to_ixdtf_string(display))
    }

    pub(crate) fn to_json<'a>(this: JsLocal<'a>, cx: &mut JsScope<'a>) -> JsResult<JSValue> {
        let g = cx.global();
        let date = Self::this(g, this, "toJSON")?.0.clone();
        convert::string(g, &date.to_ixdtf_string(DisplayCalendar::Auto))
    }

    pub(crate) fn to_locale_string<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let date = Self::this(g, this, "toLocaleString")?.0.clone();
        convert::string(g, &locale_date(&date))
    }

    pub(crate) fn to_plain_month_day<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let date = Self::this(g, this, "toPlainMonthDay")?.0.clone();
        let month_day = lib(g, date.to_plain_month_day())?;
        Ok(crate::plain_month_day::PlainMonthDay(month_day).to_js(g))
    }

    pub(crate) fn to_plain_year_month<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let date = Self::this(g, this, "toPlainYearMonth")?.0.clone();
        let year_month = lib(g, date.to_plain_year_month())?;
        Ok(crate::plain_year_month::PlainYearMonth(year_month).to_js(g))
    }

    pub(crate) fn to_zoned_date_time<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        item: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let date = Self::this(g, this, "toZonedDateTime")?.0.clone();
        let item = item.to_js();
        let named = if item.is_object()
            && item.as_class_ref::<crate::zoned_date_time::ZonedDateTime>().is_none()
        {
            Some(convert::get(g, item, "timeZone")?).filter(|zone| !zone.is_undefined())
        } else {
            None
        };
        let (time_zone, time) = match named {
            Some(zone) => {
                let time_zone = convert::time_zone(g, zone)?;
                (time_zone, convert::get(g, item, "plainTime")?)
            }
            None => (convert::time_zone(g, item)?, JSValue::UNDEFINED),
        };
        let time = if time.is_undefined() {
            None
        } else {
            Some(from::time(g, time, JSValue::UNDEFINED)?)
        };
        let zoned = lib(g, date.to_zoned_date_time_with_provider(time_zone, time, &Zones))?;
        Ok(crate::zoned_date_time::ZonedDateTime::new(zoned).to_js(g))
    }

    calendar_getters!();
}
