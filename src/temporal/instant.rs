//! `Temporal.Instant`.

use bun_jsc::bindgen::{JsLocal, JsNewTarget, JsScope};
use bun_jsc::{JSGlobalObject, JSValue, JsClass, JsResult};
use temporal_rs::options::{ToStringRoundingOptions, Unit};
use temporal_rs::Duration;

use crate::convert::{self, lib, range_error};
use crate::from;
use crate::provider::Zones;
use crate::receiver::{getters, receiver, value_of};

/// Boxed: a JS object holds nothing that is aligned to more than 8 bytes.
pub(crate) struct Instant(Box<temporal_rs::Instant>);

impl Instant {
    pub(crate) fn new(value: temporal_rs::Instant) -> Self {
        Instant(Box::new(value))
    }

    pub(crate) fn get(&self) -> temporal_rs::Instant {
        *self.0
    }
}

const DIFFERENCE: core::ops::RangeInclusive<Unit> = Unit::Nanosecond..=Unit::Hour;

fn to_js(g: &JSGlobalObject, instant: temporal_rs::Instant) -> JSValue {
    Instant::new(instant).to_js(g)
}

fn at(g: &JSGlobalObject, nanoseconds: i128, class: &str) -> JsResult<temporal_rs::Instant> {
    temporal_rs::Instant::try_new(nanoseconds).or_else(|_| {
        Err(range_error(
            g,
            format_args!(
                "{nanoseconds} epoch nanoseconds is outside of the supported range for Temporal.{class}"
            ),
        ))
    })
}

/// `ToBigInt` and the range of an instant.
pub(crate) fn from_big_int(
    g: &JSGlobalObject,
    value: JSValue,
    class: &str,
) -> JsResult<temporal_rs::Instant> {
    let value = convert::to_big_int(g, value)?;
    let digits = convert::text(g, value)?;
    match core::str::from_utf8(&digits).ok().and_then(|digits| digits.parse::<i128>().ok()) {
        Some(nanoseconds) => at(g, nanoseconds, class),
        None => Err(range_error(
            g,
            format_args!(
                "{} epoch nanoseconds is outside of the supported range for Temporal.{class}",
                convert::lossy(&digits)
            ),
        )),
    }
}

/// The duration of `add` and `subtract`, which has no units of a calendar.
fn exact_duration(g: &JSGlobalObject, value: JSValue) -> JsResult<Duration> {
    let duration = from::duration(g, value)?;
    let calendar_units = [
        ("years", duration.years()),
        ("months", duration.months()),
        ("weeks", duration.weeks()),
        ("days", duration.days()),
    ];
    match calendar_units.iter().find(|(_, value)| *value != 0) {
        Some((name, _)) => Err(range_error(
            g,
            format_args!(
                "Adding {name} not supported by Temporal.Instant. Try Temporal.ZonedDateTime instead"
            ),
        )),
        None => Ok(duration),
    }
}

impl Instant {
    receiver!("Instant");
    value_of!("Instant");

    pub(crate) fn constructor<'a>(
        cx: &mut JsScope<'a>,
        new_target: JsNewTarget<'a, Self>,
        epoch_nanoseconds: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let instant = from_big_int(cx.global(), epoch_nanoseconds.to_js(), "Instant")?;
        let structure = new_target.structure(cx)?;
        Ok(structure.create(&cx.heap, Instant::new(instant)).to_js())
    }

    pub(crate) fn from<'a>(cx: &mut JsScope<'a>, item: JsLocal<'a>) -> JsResult<JSValue> {
        let g = cx.global();
        let instant = from::instant(g, item.to_js())?;
        Ok(to_js(g, instant))
    }

    pub(crate) fn from_epoch_milliseconds<'a>(
        cx: &mut JsScope<'a>,
        epoch_milliseconds: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let number = epoch_milliseconds.to_js().to_number(g)?;
        if !number.is_finite() || number.fract() != 0.0 {
            let given = convert::text(g, JSValue::js_number(number))?;
            return Err(range_error(
                g,
                format_args!(
                    "{} is not a valid integer number of epoch milliseconds",
                    convert::lossy(&given)
                ),
            ));
        }
        let instant = at(g, (number as i128).saturating_mul(1_000_000), "Instant")?;
        Ok(to_js(g, instant))
    }

    pub(crate) fn from_epoch_nanoseconds<'a>(
        cx: &mut JsScope<'a>,
        epoch_nanoseconds: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let instant = from_big_int(g, epoch_nanoseconds.to_js(), "Instant")?;
        Ok(to_js(g, instant))
    }

    pub(crate) fn compare<'a>(
        cx: &mut JsScope<'a>,
        one: JsLocal<'a>,
        two: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let one = from::instant(g, one.to_js())?;
        let two = from::instant(g, two.to_js())?;
        Ok(JSValue::js_number(f64::from(one.as_i128().cmp(&two.as_i128()) as i8)))
    }

    pub(crate) fn add<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        duration: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let instant = Self::this(g, this, "add")?.get();
        let duration = exact_duration(g, duration.to_js())?;
        let sum = instant.add(&duration).or_else(|_| {
            Err(range_error(g, format_args!("Addition is outside of supported range for Temporal.Instant")))
        })?;
        Ok(to_js(g, sum))
    }

    pub(crate) fn subtract<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        duration: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let instant = Self::this(g, this, "subtract")?.get();
        let duration = exact_duration(g, duration.to_js())?;
        let difference = instant.subtract(&duration).or_else(|_| {
            Err(range_error(g, format_args!("Subtraction is outside of supported range for Temporal.Instant")))
        })?;
        Ok(to_js(g, difference))
    }

    pub(crate) fn until<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        other: JsLocal<'a>,
        options: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let instant = Self::this(g, this, "until")?.get();
        let other = from::instant(g, other.to_js())?;
        let settings = convert::difference_within(g, options.to_js(), DIFFERENCE)?;
        let duration = lib(g, instant.until(&other, settings))?;
        Ok(crate::duration::Duration::new(duration).to_js(g))
    }

    pub(crate) fn since<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        other: JsLocal<'a>,
        options: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let instant = Self::this(g, this, "since")?.get();
        let other = from::instant(g, other.to_js())?;
        let settings = convert::difference_within(g, options.to_js(), DIFFERENCE)?;
        let duration = lib(g, instant.since(&other, settings))?;
        Ok(crate::duration::Duration::new(duration).to_js(g))
    }

    pub(crate) fn round<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        round_to: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let instant = Self::this(g, this, "round")?.get();
        let options = convert::rounding_options(
            g,
            round_to.to_js(),
            "Temporal.Instant.prototype.round",
            Unit::Hour,
            Some(86_400_000_000_000),
        )?;
        Ok(to_js(g, lib(g, instant.round(options))?))
    }

    pub(crate) fn equals<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        other: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let instant = Self::this(g, this, "equals")?.get();
        let other = from::instant(g, other.to_js())?;
        Ok(JSValue::js_boolean(instant.as_i128() == other.as_i128()))
    }

    pub(crate) fn to_zoned_date_time_iso<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        time_zone: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let instant = Self::this(g, this, "toZonedDateTimeISO")?.get();
        let time_zone = convert::time_zone(g, time_zone.to_js())?;
        let zoned = lib(g, instant.to_zoned_date_time_iso_with_provider(time_zone, &Zones))?;
        Ok(crate::zoned_date_time::ZonedDateTime::new(zoned).to_js(g))
    }

    pub(crate) fn to_string<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        options: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let instant = Self::this(g, this, "toString")?.get();
        let options = convert::options(g, options.to_js())?;
        let precision = convert::fraction_digits_option(g, options)?;
        let rounding_mode = convert::rounding_mode_option(g, options)?;
        let smallest_unit =
            convert::unit_option(g, options, "smallestUnit", "smallestUnit is an invalid Temporal unit")?;
        let time_zone = match options {
            Some(options) => {
                let value = convert::get(g, options, "timeZone")?;
                if value.is_undefined() { None } else { Some(value) }
            }
            None => None,
        };
        if matches!(smallest_unit, Some(Unit::Hour)) {
            return Err(range_error(
                g,
                format_args!("smallestUnit cannot be \"hour\" for Instant.toString"),
            ));
        }
        convert::check_units(g, None, smallest_unit, Unit::Nanosecond..=Unit::Minute)?;
        let time_zone = match time_zone {
            Some(value) => Some(convert::time_zone(g, value)?),
            None => None,
        };
        let rounding = ToStringRoundingOptions { precision, smallest_unit, rounding_mode };
        let text = lib(g, instant.to_ixdtf_string_with_provider(time_zone, rounding, &Zones))?;
        convert::string(g, &text)
    }

    pub(crate) fn to_json<'a>(this: JsLocal<'a>, cx: &mut JsScope<'a>) -> JsResult<JSValue> {
        let g = cx.global();
        let instant = Self::this(g, this, "toJSON")?.get();
        let text = lib(
            g,
            instant.to_ixdtf_string_with_provider(None, ToStringRoundingOptions::default(), &Zones),
        )?;
        convert::string(g, &text)
    }

    pub(crate) fn to_locale_string<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let instant = Self::this(g, this, "toLocaleString")?.get();
        let zone = crate::namespace::system_time_zone(g)?;
        let zoned = lib(g, instant.to_zoned_date_time_iso_with_provider(zone, &Zones))?;
        let date = zoned.to_plain_date();
        let time = zoned.to_plain_time();
        let text = format!(
            "{}, {}",
            crate::format::date(date.year(), date.month(), date.day()),
            crate::format::time(time.hour(), time.minute(), time.second()),
        );
        convert::string(g, &text)
    }

    getters! {
        get_epoch_milliseconds "epochMilliseconds" |instant, _g| JSValue::js_number(instant.epoch_milliseconds() as f64);
        get_epoch_nanoseconds "epochNanoseconds" |instant, g| convert::big_int(g, instant.as_i128())?;
    }
}
