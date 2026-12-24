//! `Temporal.PlainTime`.

use bun_jsc::bindgen::{JsLocal, JsNewTarget, JsScope};
use bun_jsc::{JSGlobalObject, JSValue, JsClass, JsResult};
use temporal_rs::options::{ToStringRoundingOptions, Unit};

use crate::convert::{self, lib};
use crate::from;
use crate::receiver::{receiver, time_getters, value_of};

pub(crate) struct PlainTime(pub(crate) temporal_rs::PlainTime);

const DIFFERENCE: core::ops::RangeInclusive<Unit> = Unit::Nanosecond..=Unit::Hour;

fn to_js(g: &JSGlobalObject, time: temporal_rs::PlainTime) -> JSValue {
    PlainTime(time).to_js(g)
}

fn key(time: &temporal_rs::PlainTime) -> (u8, u8, u8, u16, u16, u16) {
    (
        time.hour(),
        time.minute(),
        time.second(),
        time.millisecond(),
        time.microsecond(),
        time.nanosecond(),
    )
}

/// The six parts of a time of day as arguments of a constructor.
pub(crate) fn numbers(g: &JSGlobalObject, given: [JSValue; 6], class: &str) -> JsResult<[f64; 6]> {
    let mut numbers = [0.0; 6];
    for (number, value) in numbers.iter_mut().zip(given) {
        *number = convert::argument(g, value, class)?;
    }
    Ok(numbers)
}

/// The same parts, each in the range that a clock shows.
pub(crate) fn in_range(
    g: &JSGlobalObject,
    numbers: [f64; 6],
) -> JsResult<(u8, u8, u8, u16, u16, u16)> {
    let [hour, minute, second, millisecond, microsecond, nanosecond] = numbers;
    Ok((
        convert::part(g, hour, 0.0..=23.0, "hour")? as u8,
        convert::part(g, minute, 0.0..=59.0, "minute")? as u8,
        convert::part(g, second, 0.0..=59.0, "second")? as u8,
        convert::part(g, millisecond, 0.0..=999.0, "millisecond")? as u16,
        convert::part(g, microsecond, 0.0..=999.0, "microsecond")? as u16,
        convert::part(g, nanosecond, 0.0..=999.0, "nanosecond")? as u16,
    ))
}

impl PlainTime {
    receiver!("PlainTime");
    value_of!("PlainTime");

    #[allow(clippy::too_many_arguments)]
    pub(crate) fn constructor<'a>(
        cx: &mut JsScope<'a>,
        new_target: JsNewTarget<'a, Self>,
        hour: JsLocal<'a>,
        minute: JsLocal<'a>,
        second: JsLocal<'a>,
        millisecond: JsLocal<'a>,
        microsecond: JsLocal<'a>,
        nanosecond: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let given = [hour, minute, second, millisecond, microsecond, nanosecond];
        let (hour, minute, second, millisecond, microsecond, nanosecond) =
            in_range(g, numbers(g, given.map(JsLocal::to_js), "PlainTime")?)?;
        let time = lib(
            g,
            temporal_rs::PlainTime::try_new(hour, minute, second, millisecond, microsecond, nanosecond),
        )?;
        let structure = new_target.structure(cx)?;
        Ok(structure.create(&cx.heap, PlainTime(time)).to_js())
    }

    pub(crate) fn from<'a>(
        cx: &mut JsScope<'a>,
        item: JsLocal<'a>,
        options: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let time = from::time(g, item.to_js(), options.to_js())?;
        Ok(to_js(g, time))
    }

    pub(crate) fn compare<'a>(
        cx: &mut JsScope<'a>,
        one: JsLocal<'a>,
        two: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let one = from::time(g, one.to_js(), JSValue::UNDEFINED)?;
        let two = from::time(g, two.to_js(), JSValue::UNDEFINED)?;
        Ok(convert::number(key(&one).cmp(&key(&two)) as i8))
    }

    pub(crate) fn add<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        duration: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let time = Self::this(g, this, "add")?.0;
        let duration = from::duration(g, duration.to_js())?;
        Ok(to_js(g, lib(g, time.add(&duration))?))
    }

    pub(crate) fn subtract<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        duration: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let time = Self::this(g, this, "subtract")?.0;
        let duration = from::duration(g, duration.to_js())?;
        Ok(to_js(g, lib(g, time.subtract(&duration))?))
    }

    pub(crate) fn with_fields<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        fields: JsLocal<'a>,
        options: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let time = Self::this(g, this, "with")?.0;
        let fields = fields.to_js();
        convert::partial_object(g, fields, "PlainTime")?;
        let fields = from::read(g, fields, None, from::Wanted::TIME)?;
        from::require_time(g, &fields)?;
        let options = convert::options(g, options.to_js())?;
        let overflow = convert::overflow_option(g, options)?;
        Ok(to_js(g, lib(g, time.with(fields.time_for(g, overflow)?, Some(overflow)))?))
    }

    pub(crate) fn until<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        other: JsLocal<'a>,
        options: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let time = Self::this(g, this, "until")?.0;
        let other = from::time(g, other.to_js(), JSValue::UNDEFINED)?;
        let settings = convert::difference_within(g, options.to_js(), DIFFERENCE)?;
        let duration = lib(g, time.until(&other, settings))?;
        Ok(crate::duration::Duration::new(duration).to_js(g))
    }

    pub(crate) fn since<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        other: JsLocal<'a>,
        options: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let time = Self::this(g, this, "since")?.0;
        let other = from::time(g, other.to_js(), JSValue::UNDEFINED)?;
        let settings = convert::difference_within(g, options.to_js(), DIFFERENCE)?;
        let duration = lib(g, time.since(&other, settings))?;
        Ok(crate::duration::Duration::new(duration).to_js(g))
    }

    pub(crate) fn round<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        round_to: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let time = Self::this(g, this, "round")?.0;
        let options = convert::rounding_options(
            g,
            round_to.to_js(),
            "Temporal.PlainTime.prototype.round",
            Unit::Hour,
            None,
        )?;
        Ok(to_js(g, lib(g, time.round(options))?))
    }

    pub(crate) fn equals<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        other: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let time = Self::this(g, this, "equals")?.0;
        let other = from::time(g, other.to_js(), JSValue::UNDEFINED)?;
        Ok(JSValue::js_boolean(key(&time) == key(&other)))
    }

    pub(crate) fn to_string<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        options: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let time = Self::this(g, this, "toString")?.0;
        let options = convert::options(g, options.to_js())?;
        let precision = convert::fraction_digits_option(g, options)?;
        let rounding_mode = convert::rounding_mode_option(g, options)?;
        let smallest_unit =
            convert::unit_option(g, options, "smallestUnit", "smallestUnit is an invalid Temporal unit")?;
        convert::check_units(g, None, smallest_unit, Unit::Nanosecond..=Unit::Minute)?;
        let rounding = ToStringRoundingOptions { precision, smallest_unit, rounding_mode };
        convert::string(g, &lib(g, time.to_ixdtf_string(rounding))?)
    }

    pub(crate) fn to_json<'a>(this: JsLocal<'a>, cx: &mut JsScope<'a>) -> JsResult<JSValue> {
        let g = cx.global();
        let time = Self::this(g, this, "toJSON")?.0;
        let text = lib(g, time.to_ixdtf_string(ToStringRoundingOptions::default()))?;
        convert::string(g, &text)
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

    time_getters!();
}
