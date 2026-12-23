//! `Temporal.ZonedDateTime`.

use bun_jsc::bindgen::{JsLocal, JsNewTarget, JsScope};
use bun_jsc::{JSGlobalObject, JSValue, JsClass, JsResult};
use temporal_rs::options::{
    DisplayCalendar, DisplayOffset, DisplayTimeZone, OffsetDisambiguation,
    ToStringRoundingOptions, Unit,
};
use temporal_rs::{Calendar, TimeZone};
use timezone_provider::provider::TransitionDirection;

use crate::convert::{self, lib, lossy, range_error, type_error};
use crate::from;
use crate::provider::Zones;
use crate::receiver::{calendar_getters, receiver, time_getters, value_of};

/// Boxed: a JS object holds nothing that is aligned to more than 8 bytes.
pub(crate) struct ZonedDateTime(pub(crate) Box<temporal_rs::ZonedDateTime>);

impl ZonedDateTime {
    pub(crate) fn new(value: temporal_rs::ZonedDateTime) -> Self {
        ZonedDateTime(Box::new(value))
    }
}

const DIFFERENCE: core::ops::RangeInclusive<Unit> = Unit::Nanosecond..=Unit::Year;

fn to_js(g: &JSGlobalObject, zoned: temporal_rs::ZonedDateTime) -> JSValue {
    ZonedDateTime::new(zoned).to_js(g)
}

pub(crate) fn at(
    g: &JSGlobalObject,
    nanoseconds: i128,
    time_zone: TimeZone,
    calendar: Calendar,
) -> JsResult<temporal_rs::ZonedDateTime> {
    lib(
        g,
        temporal_rs::ZonedDateTime::try_new_with_provider(nanoseconds, time_zone, calendar, &Zones),
    )
}

/// `ToBigInt` of the argument of the constructor, which is in the range of an instant.
fn epoch_nanoseconds(g: &JSGlobalObject, value: JSValue) -> JsResult<i128> {
    let value = convert::to_big_int(g, value)?;
    let digits = convert::text(g, value)?;
    let nanoseconds = core::str::from_utf8(&digits)
        .ok()
        .and_then(|digits| digits.parse::<i128>().ok())
        .filter(|nanoseconds| temporal_rs::Instant::try_new(*nanoseconds).is_ok());
    nanoseconds.ok_or_else(|| {
        range_error(
            g,
            format_args!(
                "{} epoch nanoseconds is outside of the supported range for Temporal.ZonedDateTime",
                lossy(&digits)
            ),
        )
    })
}

fn identifier_of(g: &JSGlobalObject, value: JSValue) -> JsResult<TimeZone> {
    if !value.is_string() {
        return Err(type_error(
            g,
            format_args!("Temporal.ZonedDateTime timeZoneIdentifier must be a string"),
        ));
    }
    let id = convert::text(g, value)?;
    core::str::from_utf8(&id)
        .ok()
        .and_then(|id| TimeZone::try_from_identifier_str_with_provider(id, &Zones).ok())
        .ok_or_else(|| {
            range_error(
                g,
                format_args!("'{}' is not a valid time zone identifier", lossy(&id)),
            )
        })
}

fn calendar_argument(g: &JSGlobalObject, value: JSValue) -> JsResult<Calendar> {
    if value.is_undefined() {
        return Ok(Calendar::default());
    }
    if !value.is_string() {
        return Err(type_error(
            g,
            format_args!("Temporal.ZonedDateTime calendar must be a string"),
        ));
    }
    let id = convert::text(g, value)?;
    Calendar::try_from_utf8(&id).or_else(|_| {
        Err(range_error(
            g,
            format_args!("'{}' is not a valid calendar identifier", lossy(&id)),
        ))
    })
}

/// `GetDirectionOption` of `getTimeZoneTransition`.
fn direction_of(g: &JSGlobalObject, value: JSValue) -> JsResult<TransitionDirection> {
    let missing = "Temporal.ZonedDateTime.prototype.getTimeZoneTransition requires a 'direction' option";
    if value.is_undefined() {
        return Err(type_error(g, format_args!("{missing}")));
    }
    let given = if value.is_string() {
        convert::text(g, value)?
    } else {
        let options = convert::options(g, value)?;
        match convert::string_option(g, options, "direction")? {
            Some(given) => given,
            None => return Err(range_error(g, format_args!("{missing}"))),
        }
    };
    match &given[..] {
        b"next" => Ok(TransitionDirection::Next),
        b"previous" => Ok(TransitionDirection::Previous),
        _ => Err(range_error(
            g,
            format_args!("direction must be \"next\" or \"previous\""),
        )),
    }
}

fn text_of(
    g: &JSGlobalObject,
    zoned: &temporal_rs::ZonedDateTime,
    offset: DisplayOffset,
    time_zone: DisplayTimeZone,
    calendar: DisplayCalendar,
    rounding: ToStringRoundingOptions,
) -> JsResult<JSValue> {
    let text = lib(
        g,
        zoned.to_ixdtf_string_with_provider(offset, time_zone, calendar, rounding, &Zones),
    )?;
    convert::string(g, &text)
}

/// What `Bun.deepEquals` compares: the instant, the zone as given and the calendar.
pub(crate) fn identity(
    zoned: &temporal_rs::ZonedDateTime,
) -> (i128, Option<String>, &'static str) {
    (
        zoned.epoch_nanoseconds().as_i128(),
        zoned.time_zone().identifier_with_provider(&Zones).ok(),
        zoned.calendar().identifier(),
    )
}

fn plain_text(
    g: &JSGlobalObject,
    zoned: &temporal_rs::ZonedDateTime,
) -> JsResult<JSValue> {
    text_of(
        g,
        zoned,
        DisplayOffset::Auto,
        DisplayTimeZone::Auto,
        DisplayCalendar::Auto,
        ToStringRoundingOptions::default(),
    )
}

impl ZonedDateTime {
    receiver!("ZonedDateTime");
    value_of!("ZonedDateTime");

    pub(crate) fn constructor<'a>(
        cx: &mut JsScope<'a>,
        new_target: JsNewTarget<'a, Self>,
        nanoseconds: JsLocal<'a>,
        time_zone: JsLocal<'a>,
        calendar: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let nanoseconds = epoch_nanoseconds(g, nanoseconds.to_js())?;
        let time_zone = identifier_of(g, time_zone.to_js())?;
        let calendar = calendar_argument(g, calendar.to_js())?;
        let zoned = at(g, nanoseconds, time_zone, calendar)?;
        let structure = new_target.structure(cx)?;
        Ok(structure.create(&cx.heap, ZonedDateTime::new(zoned)).to_js())
    }

    pub(crate) fn from<'a>(
        cx: &mut JsScope<'a>,
        item: JsLocal<'a>,
        options: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let zoned = from::zoned_date_time(g, item.to_js(), options.to_js())?;
        Ok(to_js(g, zoned))
    }

    pub(crate) fn compare<'a>(
        cx: &mut JsScope<'a>,
        one: JsLocal<'a>,
        two: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let one = from::zoned_date_time(g, one.to_js(), JSValue::UNDEFINED)?;
        let two = from::zoned_date_time(g, two.to_js(), JSValue::UNDEFINED)?;
        Ok(convert::number(one.compare_instant(&two) as i8))
    }

    pub(crate) fn with_fields<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        fields: JsLocal<'a>,
        options: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let zoned = Self::this(g, this, "with")?.0.as_ref().clone();
        let fields = fields.to_js();
        let refused = || {
            type_error(
                g,
                format_args!(
                    "Temporal.ZonedDateTime.prototype.with requires a partial Temporal object of field overrides"
                ),
            )
        };
        if !fields.is_object()
            || convert::calendar_slot(fields).is_some()
            || fields.as_class_ref::<crate::plain_time::PlainTime>().is_some()
        {
            return Err(refused());
        }
        for name in ["calendar", "timeZone"] {
            if !convert::get(g, fields, name)?.is_undefined() {
                return Err(refused());
            }
        }
        let fields = from::read(g, fields, Some(zoned.calendar()), from::Wanted::DATE_TIME_OFFSET)?;
        if !fields.has_date() && !fields.has_time() && !fields.has_offset() {
            return Err(type_error(
                g,
                format_args!("at least one Temporal field must be provided"),
            ));
        }
        let options = convert::options(g, options.to_js())?;
        let disambiguation = convert::disambiguation_option(g, options)?;
        let offset = convert::offset_option(g, options, OffsetDisambiguation::Prefer)?;
        let overflow = convert::overflow_option(g, options)?;
        fields.check_era(g)?;
        let fields = fields.zoned(g, overflow)?;
        let result = zoned.with_with_provider(
            fields,
            Some(disambiguation),
            Some(offset),
            Some(overflow),
            &Zones,
        );
        Ok(to_js(g, lib(g, result)?))
    }

    pub(crate) fn with_plain_time<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        time: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let zoned = Self::this(g, this, "withPlainTime")?.0.as_ref().clone();
        let time = time.to_js();
        let time = if time.is_undefined() {
            None
        } else {
            Some(from::time(g, time, JSValue::UNDEFINED)?)
        };
        Ok(to_js(g, lib(g, zoned.with_plain_time_and_provider(time, &Zones))?))
    }

    pub(crate) fn with_time_zone<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        time_zone: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let zoned = Self::this(g, this, "withTimeZone")?.0.as_ref().clone();
        let time_zone = convert::time_zone(g, time_zone.to_js())?;
        Ok(to_js(g, lib(g, zoned.with_time_zone_with_provider(time_zone, &Zones))?))
    }

    pub(crate) fn with_calendar<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        calendar: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let zoned = Self::this(g, this, "withCalendar")?.0.as_ref().clone();
        let calendar = convert::calendar_like(g, calendar.to_js())?;
        Ok(to_js(g, zoned.with_calendar(calendar)))
    }

    pub(crate) fn add<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        duration: JsLocal<'a>,
        options: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let zoned = Self::this(g, this, "add")?.0.as_ref().clone();
        let duration = from::duration(g, duration.to_js())?;
        let options = convert::options(g, options.to_js())?;
        let overflow = convert::overflow_option(g, options)?;
        Ok(to_js(g, lib(g, zoned.add_with_provider(&duration, Some(overflow), &Zones))?))
    }

    pub(crate) fn subtract<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        duration: JsLocal<'a>,
        options: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let zoned = Self::this(g, this, "subtract")?.0.as_ref().clone();
        let duration = from::duration(g, duration.to_js())?;
        let options = convert::options(g, options.to_js())?;
        let overflow = convert::overflow_option(g, options)?;
        Ok(to_js(g, lib(g, zoned.subtract_with_provider(&duration, Some(overflow), &Zones))?))
    }

    pub(crate) fn until<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        other: JsLocal<'a>,
        options: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let zoned = Self::this(g, this, "until")?.0.as_ref().clone();
        let (other, settings) = difference_to(g, &zoned, other.to_js(), options.to_js())?;
        let duration = lib(g, zoned.until_with_provider(&other, settings, &Zones))?;
        Ok(crate::duration::Duration::new(duration).to_js(g))
    }

    pub(crate) fn since<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        other: JsLocal<'a>,
        options: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let zoned = Self::this(g, this, "since")?.0.as_ref().clone();
        let (other, settings) = difference_to(g, &zoned, other.to_js(), options.to_js())?;
        let duration = lib(g, zoned.since_with_provider(&other, settings, &Zones))?;
        Ok(crate::duration::Duration::new(duration).to_js(g))
    }

    pub(crate) fn round<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        round_to: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let zoned = Self::this(g, this, "round")?.0.as_ref().clone();
        let round_to = round_to.to_js();
        if round_to.is_undefined() {
            return Err(type_error(
                g,
                format_args!(
                    "Temporal.ZonedDateTime.prototype.round requires a smallestUnit option string or options object"
                ),
            ));
        }
        let options = convert::rounding_options(
            g,
            round_to,
            "Temporal.ZonedDateTime.prototype.round",
            Unit::Day,
            None,
        )?;
        Ok(to_js(g, lib(g, zoned.round_with_provider(options, &Zones))?))
    }

    pub(crate) fn start_of_day<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let zoned = Self::this(g, this, "startOfDay")?.0.as_ref().clone();
        Ok(to_js(g, lib(g, zoned.start_of_day_with_provider(&Zones))?))
    }

    pub(crate) fn get_time_zone_transition<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        direction: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let zoned = Self::this(g, this, "getTimeZoneTransition")?.0.as_ref().clone();
        let direction = direction_of(g, direction.to_js())?;
        let found = lib(g, zoned.get_time_zone_transition_with_provider(direction, &Zones))?;
        Ok(found.map_or(JSValue::NULL, |found| to_js(g, found)))
    }

    pub(crate) fn equals<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        other: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let zoned = Self::this(g, this, "equals")?.0.as_ref().clone();
        let other = from::zoned_date_time(g, other.to_js(), JSValue::UNDEFINED)?;
        Ok(JSValue::js_boolean(lib(g, zoned.equals_with_provider(&other, &Zones))?))
    }

    pub(crate) fn to_instant<'a>(this: JsLocal<'a>, cx: &mut JsScope<'a>) -> JsResult<JSValue> {
        let g = cx.global();
        let instant = Self::this(g, this, "toInstant")?.0.to_instant();
        Ok(crate::instant::Instant::new(instant).to_js(g))
    }

    pub(crate) fn to_plain_date_time<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let date_time = Self::this(g, this, "toPlainDateTime")?.0.to_plain_date_time();
        Ok(crate::plain_date_time::PlainDateTime(date_time).to_js(g))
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

    pub(crate) fn to_string<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
        options: JsLocal<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let zoned = Self::this(g, this, "toString")?.0.as_ref().clone();
        let options = convert::options(g, options.to_js())?;
        let calendar = convert::calendar_name_option(g, options)?;
        let precision = convert::fraction_digits_option(g, options)?;
        let offset = match convert::string_option(g, options, "offset")?.as_deref() {
            None | Some(b"auto") => DisplayOffset::Auto,
            Some(b"never") => DisplayOffset::Never,
            Some(_) => {
                return Err(range_error(g, format_args!("offset must be \"auto\" or \"never\"")));
            }
        };
        let rounding_mode = convert::rounding_mode_option(g, options)?;
        let smallest_unit =
            convert::unit_option(g, options, "smallestUnit", "smallestUnit is an invalid Temporal unit")?;
        let time_zone = match convert::string_option(g, options, "timeZoneName")?.as_deref() {
            None | Some(b"auto") => DisplayTimeZone::Auto,
            Some(b"never") => DisplayTimeZone::Never,
            Some(b"critical") => DisplayTimeZone::Critical,
            Some(_) => {
                return Err(range_error(
                    g,
                    format_args!("timeZoneName must be \"auto\", \"never\", or \"critical\""),
                ));
            }
        };
        if matches!(smallest_unit, Some(Unit::Hour)) {
            return Err(range_error(
                g,
                format_args!("smallestUnit cannot be \"hour\" for ZonedDateTime.toString"),
            ));
        }
        convert::check_units(g, None, smallest_unit, Unit::Nanosecond..=Unit::Minute)?;
        let rounding = ToStringRoundingOptions { precision, smallest_unit, rounding_mode };
        text_of(g, &zoned, offset, time_zone, calendar, rounding)
    }

    pub(crate) fn to_json<'a>(this: JsLocal<'a>, cx: &mut JsScope<'a>) -> JsResult<JSValue> {
        let g = cx.global();
        let zoned = Self::this(g, this, "toJSON")?.0.as_ref().clone();
        plain_text(g, &zoned)
    }

    pub(crate) fn to_locale_string<'a>(
        this: JsLocal<'a>,
        cx: &mut JsScope<'a>,
    ) -> JsResult<JSValue> {
        let g = cx.global();
        let zoned = Self::this(g, this, "toLocaleString")?.0.as_ref().clone();
        let text = format!(
            "{}, {}",
            crate::plain_date::locale_date(&zoned.to_plain_date()),
            crate::format::time(zoned.hour(), zoned.minute(), zoned.second()),
        );
        convert::string(g, &text)
    }

    calendar_getters!();
    time_getters!();

    crate::receiver::getters! {
        get_epoch_nanoseconds "epochNanoseconds" |zoned, g| convert::big_int(g, zoned.epoch_nanoseconds().as_i128())?;
        get_epoch_milliseconds "epochMilliseconds" |zoned, _g| JSValue::js_number(zoned.epoch_milliseconds() as f64);
        get_time_zone_id "timeZoneId" |zoned, g| convert::string(g, &lib(g, zoned.time_zone().identifier_with_provider(&Zones))?)?;
        get_offset "offset" |zoned, g| convert::string(g, &zoned.offset())?;
        get_offset_nanoseconds "offsetNanoseconds" |zoned, _g| JSValue::js_number(zoned.offset_nanoseconds() as f64);
        get_hours_in_day "hoursInDay" |zoned, g| JSValue::js_number(lib(g, zoned.hours_in_day_with_provider(&Zones))?);
    }
}

/// The other side and the settings of `until` and `since`, in the order of the specification.
fn difference_to(
    g: &JSGlobalObject,
    zoned: &temporal_rs::ZonedDateTime,
    other: JSValue,
    options: JSValue,
) -> JsResult<(temporal_rs::ZonedDateTime, temporal_rs::options::DifferenceSettings)> {
    let other = from::zoned_date_time(g, other, JSValue::UNDEFINED)?;
    if zoned.calendar().identifier() != other.calendar().identifier() {
        return Err(range_error(
            g,
            format_args!("cannot compute difference between ZonedDateTimes with different calendars"),
        ));
    }
    let settings = convert::difference_within(g, options, DIFFERENCE)?;
    Ok((other, settings))
}
