//! `Temporal.PlainMonthDay`.

use bun_jsc::bindgen::{JsLocal, JsNewTarget, JsScope};
use bun_jsc::{JSGlobalObject, JSValue, JsClass, JsResult};
use temporal_rs::options::{DisplayCalendar, Overflow};

use crate::convert::{self, lib, range_error, type_error};
use crate::from;
use crate::receiver::{getters, receiver};

pub(crate) struct PlainMonthDay(pub(crate) temporal_rs::PlainMonthDay);

fn to_js(g: &JSGlobalObject, month_day: temporal_rs::PlainMonthDay) -> JSValue {
    PlainMonthDay(month_day).to_js(g)
}

impl PlainMonthDay {
    receiver!("PlainMonthDay");

    pub(crate) fn value_of<'a>(this: JsLocal<'a>, cx: &mut JsScope<'a>) -> JsResult<JSValue> {
        let g = cx.global();
        Self::this(g, this, "valueOf")?;
        Err(type_error(
            g,
            format_args!(
                "Temporal.PlainMonthDay.prototype.valueOf must not be called. To compare PlainMonthDay values, use Temporal.PlainDate.compare on the corresponding PlainDate objects."
            ),
        ))
    }

    pub(crate) fn constructor<'a>(
        cx: &mut JsScope<'a>,
        new_target: JsNewTarget<'a, Self>,
        month: JsLocal<'a>,
        day: JsLocal<'a>,
        calendar: JsLocal<'a>,
        reference_year: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let month = convert::truncated(g, month.to_js(), "Temporal.PlainMonthDay month property")?;
        let day = convert::truncated(g, day.to_js(), "Temporal.PlainMonthDay day property")?;
        let calendar = calendar.to_js();
        if !calendar.is_undefined() && !calendar.is_string() {
            return Err(type_error(g, format_args!("calendar must be a string")));
        }
        let calendar = convert::constructor_calendar(g, calendar)?;
        let reference_year = reference_year.to_js();
        let year = if reference_year.is_undefined() {
            1972.0
        } else {
            convert::truncated(g, reference_year, "Temporal.PlainMonthDay year property")?
        };
        let invalid = || {
            range_error(
                g,
                format_args!("PlainMonthDay: date out of range of ECMAScript representation"),
            )
        };
        if !(1.0..=12.0).contains(&month)
            || !(1.0..=31.0).contains(&day)
            || !(-275_760.0..=275_760.0).contains(&year)
        {
            return Err(invalid());
        }
        temporal_rs::PlainDate::try_new_iso(year as i32, month as u8, day as u8)
            .map_err(|_| invalid())?;
        let month_day = temporal_rs::PlainMonthDay::new_with_overflow(
            month as u8,
            day as u8,
            calendar,
            Overflow::Reject,
            Some(year as i32),
        )
        .map_err(|_| invalid())?;
        let structure = new_target.structure(cx)?;
        Ok(structure.create(&cx.heap, PlainMonthDay(month_day)).to_js())
    }

    pub(crate) fn from<'a>(
        cx: &mut JsScope<'a>,
        item: JsLocal<'a>,
        options: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let month_day = from::month_day(g, item.to_js(), options.to_js())?;
        Ok(to_js(g, month_day))
    }

    pub(crate) fn to_plain_date<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        item: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let month_day = Self::this(g, this, "toPlainDate")?.0.clone();
        let item = item.to_js();
        if !item.is_object() {
            return Err(type_error(
                g,
                format_args!("Temporal.PlainMonthDay.prototype.toPlainDate: item is not an object"),
            ));
        }
        let fields = from::read(g, item, Some(month_day.calendar()), from::Wanted::YEAR)?;
        if !fields.has_date() {
            return Err(type_error(
                g,
                format_args!(
                    "Temporal.PlainMonthDay.prototype.toPlainDate: item does not have a year or era/eraYear field"
                ),
            ));
        }
        fields.check_era(g)?;
        let date = lib(g, month_day.to_plain_date(Some(fields.date())))?;
        Ok(crate::plain_date::PlainDate(date).to_js(g))
    }

    pub(crate) fn with_fields<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        fields: JsLocal<'a>,
        options: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let month_day = Self::this(g, this, "with")?.0.clone();
        let fields = fields.to_js();
        convert::partial_object(g, fields, "PlainMonthDay")?;
        let fields = from::read(g, fields, Some(month_day.calendar()), from::Wanted::DATE)?;
        if !fields.has_date() {
            return Err(type_error(
                g,
                format_args!("Object must contain at least one Temporal date property"),
            ));
        }
        let options = convert::options(g, options.to_js())?;
        let overflow = convert::overflow_option(g, options)?;
        fields.check_era(g)?;
        Ok(to_js(g, lib(g, month_day.with(fields.date(), Some(overflow)))?))
    }

    pub(crate) fn equals<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        other: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let month_day = Self::this(g, this, "equals")?.0.clone();
        let other = from::month_day(g, other.to_js(), JSValue::UNDEFINED)?;
        Ok(JSValue::js_boolean(month_day == other))
    }

    pub(crate) fn to_string<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        options: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let month_day = Self::this(g, this, "toString")?.0.clone();
        let options = convert::options(g, options.to_js())?;
        let display = convert::calendar_name_option(g, options)?;
        convert::string(g, &month_day.to_ixdtf_string(display))
    }

    pub(crate) fn to_json<'a>(this: JsLocal<'a>, cx: &mut JsScope<'a>) -> JsResult<JSValue> {
        let g = cx.global();
        let month_day = Self::this(g, this, "toJSON")?.0.clone();
        convert::string(g, &month_day.to_ixdtf_string(DisplayCalendar::Auto))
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
        get_day "day" |date, _g| convert::number(date.day());
        get_month_code "monthCode" |date, g| convert::string(g, date.month_code().as_str())?;
    }
}
