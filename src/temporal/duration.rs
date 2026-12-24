//! `Temporal.Duration`.

use bun_jsc::bindgen::{JsLocal, JsNewTarget, JsScope};
use bun_jsc::{JSGlobalObject, JSValue, JsClass, JsResult};
use temporal_rs::options::{RelativeTo, RoundingOptions, ToStringRoundingOptions, Unit};

use crate::convert::{self, lib, range_error, type_error};
use crate::from;
use crate::provider::Zones;
use crate::receiver::{getters, receiver, value_of};

/// Boxed: a JS object holds nothing that is aligned to more than 8 bytes.
pub(crate) struct Duration(Box<temporal_rs::Duration>);

impl Duration {
    pub(crate) fn new(value: temporal_rs::Duration) -> Self {
        Duration(Box::new(value))
    }

    pub(crate) fn get(&self) -> temporal_rs::Duration {
        *self.0
    }
}

fn to_js(g: &JSGlobalObject, duration: temporal_rs::Duration) -> JSValue {
    Duration::new(duration).to_js(g)
}

fn has_calendar_units(duration: &temporal_rs::Duration) -> bool {
    duration.years() != 0 || duration.months() != 0 || duration.weeks() != 0
}

fn parts_of(duration: &temporal_rs::Duration) -> [f64; 10] {
    [
        duration.years() as f64,
        duration.months() as f64,
        duration.weeks() as f64,
        duration.days() as f64,
        duration.hours() as f64,
        duration.minutes() as f64,
        duration.seconds() as f64,
        duration.milliseconds() as f64,
        duration.microseconds() as f64,
        duration.nanoseconds() as f64,
    ]
}

/// `add` and `subtract`, which have no units of a calendar.
fn exact(
    g: &JSGlobalObject,
    one: &temporal_rs::Duration,
    two: &temporal_rs::Duration,
) -> JsResult<()> {
    if has_calendar_units(one) || has_calendar_units(two) {
        return Err(range_error(
            g,
            format_args!(
                "Cannot add or subtract durations with calendar units (years, months, or weeks)"
            ),
        ));
    }
    Ok(())
}

fn require_relative_to(
    g: &JSGlobalObject,
    relative_to: &Option<RelativeTo>,
    needed: bool,
    verb: &str,
) -> JsResult<()> {
    if relative_to.is_none() && needed {
        return Err(range_error(
            g,
            format_args!(
                "Cannot {verb} a duration of years, months, or weeks without a relativeTo option"
            ),
        ));
    }
    Ok(())
}

impl Duration {
    receiver!("Duration");
    value_of!("Duration");

    #[allow(clippy::too_many_arguments)]
    pub(crate) fn constructor<'a>(
        cx: &mut JsScope<'a>,
        new_target: JsNewTarget<'a, Self>,
        years: JsLocal<'a>,
        months: JsLocal<'a>,
        weeks: JsLocal<'a>,
        days: JsLocal<'a>,
        hours: JsLocal<'a>,
        minutes: JsLocal<'a>,
        seconds: JsLocal<'a>,
        milliseconds: JsLocal<'a>,
        microseconds: JsLocal<'a>,
        nanoseconds: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let mut parts = [Some(0.0); 10];
        let given = [
            years,
            months,
            weeks,
            days,
            hours,
            minutes,
            seconds,
            milliseconds,
            microseconds,
            nanoseconds,
        ];
        for (part, value) in parts.iter_mut().zip(given) {
            let value = value.to_js();
            if !value.is_undefined() {
                *part = Some(from::whole(g, value)?);
            }
        }
        let duration = from::duration_of(g, parts)?;
        let structure = new_target.structure(cx)?;
        Ok(structure.create(&cx.heap, Duration::new(duration)).to_js())
    }

    pub(crate) fn from<'a>(cx: &mut JsScope<'a>, item: JsLocal<'a>) -> JsResult<JSValue> {
        let g = cx.global();
        let duration = from::duration(g, item.to_js())?;
        Ok(to_js(g, duration))
    }

    pub(crate) fn compare<'a>(
        cx: &mut JsScope<'a>,
        one: JsLocal<'a>,
        two: JsLocal<'a>,
        options: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let one = from::duration(g, one.to_js())?;
        let two = from::duration(g, two.to_js())?;
        let options = convert::options(g, options.to_js())?;
        let relative_to = from::relative_to(g, options)?;
        if parts_of(&one) == parts_of(&two) {
            return Ok(JSValue::js_number(0.0));
        }
        let needed = has_calendar_units(&one) || has_calendar_units(&two);
        require_relative_to(g, &relative_to, needed, "compare")?;
        let order = lib(g, one.compare_with_provider(&two, relative_to, &Zones))?;
        Ok(JSValue::js_number(f64::from(order as i8)))
    }

    pub(crate) fn with_fields<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        fields: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let duration = Self::this(g, this, "with")?.get();
        let fields = fields.to_js();
        if !fields.is_object() {
            return Err(type_error(
                g,
                format_args!("First argument to Temporal.Duration.prototype.with must be an object"),
            ));
        }
        let mut parts = from::partial_duration(g, fields)?;
        for (part, own) in parts.iter_mut().zip(parts_of(&duration)) {
            part.get_or_insert(own);
        }
        Ok(to_js(g, from::duration_of(g, parts)?))
    }

    pub(crate) fn negated<'a>(this: JsLocal<'a>, cx: &mut JsScope<'a>) -> JsResult<JSValue> {
        let g = cx.global();
        let duration = Self::this(g, this, "negated")?.get();
        Ok(to_js(g, duration.negated()))
    }

    pub(crate) fn abs<'a>(this: JsLocal<'a>, cx: &mut JsScope<'a>) -> JsResult<JSValue> {
        let g = cx.global();
        let duration = Self::this(g, this, "abs")?.get();
        Ok(to_js(g, duration.abs()))
    }

    pub(crate) fn add<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        other: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let duration = Self::this(g, this, "add")?.get();
        let other = from::duration(g, other.to_js())?;
        exact(g, &duration, &other)?;
        Ok(to_js(g, duration.add(&other).map_err(|_| from::duration_range(g))?))
    }

    pub(crate) fn subtract<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        other: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let duration = Self::this(g, this, "subtract")?.get();
        let other = from::duration(g, other.to_js())?;
        exact(g, &duration, &other)?;
        Ok(to_js(g, duration.subtract(&other).map_err(|_| from::duration_range(g))?))
    }

    pub(crate) fn round<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        round_to: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let duration = Self::this(g, this, "round")?.get();
        let mut rounding = RoundingOptions::default();
        rounding.largest_unit = None;
        let mut relative_to = None;
        match convert::round_to(g, round_to.to_js(), "Temporal.Duration.prototype.round")? {
            convert::RoundTo::Unit(unit) => rounding.smallest_unit = Some(unit),
            convert::RoundTo::Options(object) => {
                let options = Some(object);
                rounding.largest_unit = convert::unit_option(
                    g,
                    options,
                    "largestUnit",
                    "largestUnit is an invalid Temporal unit",
                )?;
                relative_to = from::relative_to(g, options)?;
                rounding.increment = convert::rounding_increment_option(g, options)?;
                rounding.rounding_mode = convert::rounding_mode_option(g, options)?;
                rounding.smallest_unit = convert::unit_option(
                    g,
                    options,
                    "smallestUnit",
                    "smallestUnit is an invalid Temporal unit",
                )?;
            }
        }
        if rounding.largest_unit.is_none() && rounding.smallest_unit.is_none() {
            return Err(range_error(
                g,
                format_args!("Cannot round without a smallestUnit or largestUnit option"),
            ));
        }
        convert::check_units(
            g,
            rounding.largest_unit,
            rounding.smallest_unit,
            Unit::Nanosecond..=Unit::Year,
        )?;
        let calendar_unit = |unit: Option<Unit>| {
            matches!(unit, Some(Unit::Week | Unit::Month | Unit::Year))
        };
        let needed = has_calendar_units(&duration)
            || calendar_unit(rounding.largest_unit)
            || calendar_unit(rounding.smallest_unit);
        require_relative_to(g, &relative_to, needed, "round")?;
        let rounded = lib(g, duration.round_with_provider(rounding, relative_to, &Zones))?;
        Ok(to_js(g, rounded))
    }

    pub(crate) fn total<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        total_of: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let duration = Self::this(g, this, "total")?.get();
        let total_of = total_of.to_js();
        if total_of.is_undefined() {
            return Err(type_error(
                g,
                format_args!("Temporal.Duration.prototype.total requires an options argument"),
            ));
        }
        let invalid = "unit is an invalid Temporal unit";
        let mut relative_to = None;
        let unit = if total_of.is_string() {
            convert::unit_named(&convert::text(g, total_of)?)
        } else {
            let options = convert::options(g, total_of)?;
            relative_to = from::relative_to(g, options)?;
            convert::unit_option(g, options, "unit", invalid)?
        };
        let Some(unit) = unit.filter(|unit| *unit != Unit::Auto) else {
            return Err(range_error(g, format_args!("{invalid}")));
        };
        let needed = has_calendar_units(&duration)
            || matches!(unit, Unit::Week | Unit::Month | Unit::Year);
        require_relative_to(g, &relative_to, needed, "total")?;
        let total = lib(g, duration.total_with_provider(unit, relative_to, &Zones))?;
        Ok(JSValue::js_number(total.as_inner()))
    }

    pub(crate) fn to_string<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        options: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let duration = Self::this(g, this, "toString")?.get();
        let options = convert::options(g, options.to_js())?;
        let precision = convert::fraction_digits_option(g, options)?;
        let rounding_mode = convert::rounding_mode_option(g, options)?;
        let smallest_unit =
            convert::unit_option(g, options, "smallestUnit", "smallestUnit is an invalid Temporal unit")?;
        if matches!(
            smallest_unit,
            Some(Unit::Auto | Unit::Minute | Unit::Hour | Unit::Day | Unit::Week | Unit::Month | Unit::Year)
        ) {
            return Err(range_error(
                g,
                format_args!("smallestUnit must not be \"minute\" or larger"),
            ));
        }
        let rounding = ToStringRoundingOptions { precision, smallest_unit, rounding_mode };
        convert::string(g, &lib(g, duration.as_temporal_string(rounding))?)
    }

    pub(crate) fn to_json<'a>(this: JsLocal<'a>, cx: &mut JsScope<'a>) -> JsResult<JSValue> {
        let g = cx.global();
        let duration = Self::this(g, this, "toJSON")?.get();
        let text = lib(g, duration.as_temporal_string(ToStringRoundingOptions::default()))?;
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

    getters! {
        get_years "years" |duration, _g| convert::number(duration.years() as f64);
        get_months "months" |duration, _g| convert::number(duration.months() as f64);
        get_weeks "weeks" |duration, _g| convert::number(duration.weeks() as f64);
        get_days "days" |duration, _g| convert::number(duration.days() as f64);
        get_hours "hours" |duration, _g| convert::number(duration.hours() as f64);
        get_minutes "minutes" |duration, _g| convert::number(duration.minutes() as f64);
        get_seconds "seconds" |duration, _g| convert::number(duration.seconds() as f64);
        get_milliseconds "milliseconds" |duration, _g| convert::number(duration.milliseconds() as f64);
        get_microseconds "microseconds" |duration, _g| convert::number(duration.microseconds() as f64);
        get_nanoseconds "nanoseconds" |duration, _g| convert::number(duration.nanoseconds() as f64);
        get_sign "sign" |duration, _g| convert::number(f64::from(duration.sign() as i8));
        get_blank "blank" |duration, _g| JSValue::js_boolean(duration.is_zero());
    }
}
