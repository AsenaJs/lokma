//! What the rest of the runtime asks `Temporal`. The callers declare these functions with the types of `bun_jsc`.

use bun_jsc::{JSGlobalObject, JSValue, JsClass, JsError, JsResult, TemporalType};
use bun_removable_features::Feature;
use temporal_rs::options::{DisplayCalendar, ToStringRoundingOptions};
use temporal_rs::{PlainDate, PlainDateTime, PlainTime, TimeZone, UtcOffset};

use crate::convert::{self, lib, lossy, range_error};
use crate::duration::Duration;
use crate::instant::Instant;
use crate::plain_date::PlainDate as PlainDateObject;
use crate::plain_date_time::PlainDateTime as PlainDateTimeObject;
use crate::plain_month_day::PlainMonthDay as PlainMonthDayObject;
use crate::plain_time::PlainTime as PlainTimeObject;
use crate::plain_year_month::PlainYearMonth as PlainYearMonthObject;
use crate::provider::Zones;
use crate::zoned_date_time::ZonedDateTime as ZonedDateTimeObject;

/// `JSC::TemporalType` of a value.
#[unsafe(no_mangle)]
pub extern "C" fn Bun__JSValue__temporalType(value: JSValue) -> TemporalType {
    if !value.is_object() {
        TemporalType::None
    } else if value.is::<Instant>() {
        TemporalType::Instant
    } else if value.is::<PlainDateTimeObject>() {
        TemporalType::PlainDateTime
    } else if value.is::<PlainDateObject>() {
        TemporalType::PlainDate
    } else if value.is::<PlainTimeObject>() {
        TemporalType::PlainTime
    } else if value.is::<ZonedDateTimeObject>() {
        TemporalType::ZonedDateTime
    } else if value.is::<PlainYearMonthObject>() {
        TemporalType::PlainYearMonth
    } else if value.is::<PlainMonthDayObject>() {
        TemporalType::PlainMonthDay
    } else if value.is::<Duration>() {
        TemporalType::Duration
    } else {
        TemporalType::None
    }
}

unsafe extern "C" {
    safe fn Bun__Temporal__isDisabled() -> bool;
    safe fn Bun__throwForRemovedFeature(global: &JSGlobalObject, feature: u16) -> JSValue;
}

/// The object of a date or a time of TOML. `kind` is a `bun_ast::E::TomlDateTimeKind`.
fn from_literal(g: &JSGlobalObject, text: &[u8], kind: u8) -> JsResult<JSValue> {
    if Bun__Temporal__isDisabled() {
        return Err(convert::type_error(
            g,
            format_args!("Date/time values require Temporal, which is disabled in this process"),
        ));
    }
    let invalid = || range_error(g, format_args!("'{}' is not a valid date or time", lossy(text)));
    Ok(match kind {
        1 => Instant::new(temporal_rs::Instant::from_utf8(text).map_err(|_| invalid())?).to_js(g),
        2 => PlainDateTimeObject(PlainDateTime::from_utf8(text).map_err(|_| invalid())?).to_js(g),
        3 => PlainDateObject(PlainDate::from_utf8(text).map_err(|_| invalid())?).to_js(g),
        4 => PlainTimeObject(PlainTime::from_utf8(text).map_err(|_| invalid())?).to_js(g),
        _ => return Err(invalid()),
    })
}

/// Returns `JSValue::ZERO` with the exception pending. The `unsafe` block reads the bytes that the caller lends.
///
/// # Safety
/// `text` points at `length` bytes.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn Bun__Temporal__fromDateTimeLiteral(
    global: &JSGlobalObject,
    text: *const u8,
    length: usize,
    kind: u8,
) -> JSValue {
    if bun_removable_features::is_removed(Feature::Temporal) {
        return Bun__throwForRemovedFeature(global, Feature::Temporal.index());
    }
    let text = unsafe { bun_core::ffi::slice(text, length) };
    bun_removable_features::removable_body!(Temporal, ReturnDefault, {
        from_literal(global, text, kind).unwrap_or_else(|error| {
            if matches!(error, JsError::OutOfMemory) {
                let _ = global.throw_out_of_memory();
            }
            JSValue::ZERO
        })
    })
}

/// The offset in minutes to write an instant with, so that its local year has the four digits of TOML: `preferred` if
/// that fits, else the closest whole hour that does, or whole minute.
fn toml_offset(epoch_nanoseconds: i128, preferred: i128) -> Option<i128> {
    const MINUTE: i128 = 60_000_000_000;
    const HOUR: i128 = 60 * MINUTE;
    const FIRST: i128 = -62_167_219_200 * 1_000_000_000;
    const END: i128 = 253_402_300_800 * 1_000_000_000;
    const MOST: i128 = 23 * HOUR + 59 * MINUTE;
    let up = |value: i128, unit: i128| value.div_euclid(unit) * unit + if value.rem_euclid(unit) == 0 { 0 } else { unit };
    let down = |value: i128, unit: i128| value.div_euclid(unit) * unit;
    let low = up(FIRST - epoch_nanoseconds, MINUTE).max(-MOST);
    let high = down(END - 1 - epoch_nanoseconds, MINUTE).min(MOST);
    if low > high {
        return None;
    }
    Some(if preferred < low {
        let hour = up(low, HOUR);
        if hour <= high { hour } else { low }
    } else if preferred > high {
        let hour = down(high, HOUR);
        if hour >= low { hour } else { high }
    } else {
        preferred
    })
}

fn instant_text(
    g: &JSGlobalObject,
    instant: temporal_rs::Instant,
    offset: Option<i128>,
) -> JsResult<String> {
    let zone = offset.map(|offset| TimeZone::from(UtcOffset::from_minutes((offset / 60_000_000_000) as i16)));
    lib(g, instant.to_ixdtf_string_with_provider(zone, ToStringRoundingOptions::default(), &Zones))
}

fn toml_text(g: &JSGlobalObject, value: JSValue) -> JsResult<Option<String>> {
    if let Some(instant) = value.as_class_ref::<Instant>() {
        let Some(offset) = toml_offset(instant.get().as_i128(), 0) else {
            return Ok(None);
        };
        return instant_text(g, instant.get(), (offset != 0).then_some(offset)).map(Some);
    }
    if let Some(date_time) = value.as_class_ref::<PlainDateTimeObject>() {
        let options = ToStringRoundingOptions::default();
        return lib(g, date_time.0.to_ixdtf_string(options, DisplayCalendar::Never)).map(Some);
    }
    if let Some(date) = value.as_class_ref::<PlainDateObject>() {
        return Ok(Some(date.0.to_ixdtf_string(DisplayCalendar::Never)));
    }
    if let Some(time) = value.as_class_ref::<PlainTimeObject>() {
        return lib(g, time.0.to_ixdtf_string(ToStringRoundingOptions::default())).map(Some);
    }
    if let Some(zoned) = value.as_class_ref::<ZonedDateTimeObject>() {
        let zone_offset = i128::from(zoned.0.offset_nanoseconds());
        let is_whole = zone_offset % 60_000_000_000 == 0;
        let nanoseconds = zoned.0.epoch_nanoseconds().as_i128();
        let Some(offset) = toml_offset(nanoseconds, if is_whole { zone_offset } else { 0 }) else {
            return Ok(None);
        };
        let offset = (is_whole || offset != 0).then_some(offset);
        return instant_text(g, zoned.0.to_instant(), offset).map(Some);
    }
    Err(convert::type_error(g, format_args!("Type error")))
}

/// Writes a date or a time of TOML into `buffer` and returns its length, or -1 if its year is outside of 0000 to 9999.
/// The annotations of a calendar and of a zone, which TOML cannot carry, are left out. The `unsafe` block copies into
/// the buffer of the caller after its length has been checked.
///
/// # Safety
/// `buffer` points at `capacity` writable bytes.
#[unsafe(no_mangle)]
pub unsafe extern "C" fn Bun__Temporal__toTOMLDateTime(
    global: &JSGlobalObject,
    value: JSValue,
    _: TemporalType,
    buffer: *mut u8,
    capacity: usize,
) -> i32 {
    bun_removable_features::removable_body!(Temporal, ReturnDefault, {
        match toml_text(global, value) {
            Ok(Some(text))
                if text.starts_with(|first: char| first.is_ascii_digit()) && text.len() <= capacity =>
            {
                unsafe { core::ptr::copy_nonoverlapping(text.as_ptr(), buffer, text.len()) };
                text.len() as i32
            }
            Ok(_) => -1,
            Err(_) => 0,
        }
    })
}

/// `Bun.deepEquals` of two values of which one is an object of `Temporal`: they have no properties of their own, so what
/// they hold is compared. -1: neither is one.
#[unsafe(no_mangle)]
pub extern "C" fn Bun__Temporal__deepEquals(one: JSValue, two: JSValue) -> i32 {
    let kind = Bun__JSValue__temporalType(one);
    if kind != Bun__JSValue__temporalType(two) {
        return 0;
    }
    if matches!(kind, TemporalType::None) {
        return -1;
    }
    bun_removable_features::removable_body!(Temporal, ReturnDefault, {
        let equal = match kind {
            TemporalType::None => return -1,
            TemporalType::Instant => {
                let (one, two) = (one.as_class_ref::<Instant>(), two.as_class_ref::<Instant>());
                one.zip(two).is_some_and(|(one, two)| one.get().as_i128() == two.get().as_i128())
            }
            TemporalType::PlainDate => {
                let (one, two) = (one.as_class_ref::<PlainDateObject>(), two.as_class_ref::<PlainDateObject>());
                one.zip(two).is_some_and(|(one, two)| {
                    one.0.compare_iso(&two.0).is_eq()
                        && one.0.calendar().identifier() == two.0.calendar().identifier()
                })
            }
            TemporalType::PlainDateTime => {
                let one = one.as_class_ref::<PlainDateTimeObject>();
                let two = two.as_class_ref::<PlainDateTimeObject>();
                one.zip(two).is_some_and(|(one, two)| {
                    one.0.compare_iso(&two.0).is_eq()
                        && one.0.calendar().identifier() == two.0.calendar().identifier()
                })
            }
            TemporalType::PlainTime => {
                let (one, two) = (one.as_class_ref::<PlainTimeObject>(), two.as_class_ref::<PlainTimeObject>());
                one.zip(two).is_some_and(|(one, two)| {
                    one.0.to_ixdtf_string(ToStringRoundingOptions::default()).ok()
                        == two.0.to_ixdtf_string(ToStringRoundingOptions::default()).ok()
                })
            }
            TemporalType::Duration => {
                let (one, two) = (one.as_class_ref::<Duration>(), two.as_class_ref::<Duration>());
                one.zip(two).is_some_and(|(one, two)| one.get() == two.get())
            }
            TemporalType::ZonedDateTime => {
                let one = one.as_class_ref::<ZonedDateTimeObject>();
                let two = two.as_class_ref::<ZonedDateTimeObject>();
                one.zip(two).is_some_and(|(one, two)| {
                    crate::zoned_date_time::identity(&one.0) == crate::zoned_date_time::identity(&two.0)
                })
            }
            TemporalType::PlainYearMonth => {
                let one = one.as_class_ref::<PlainYearMonthObject>();
                let two = two.as_class_ref::<PlainYearMonthObject>();
                one.zip(two).is_some_and(|(one, two)| one.0 == two.0)
            }
            TemporalType::PlainMonthDay => {
                let one = one.as_class_ref::<PlainMonthDayObject>();
                let two = two.as_class_ref::<PlainMonthDayObject>();
                one.zip(two).is_some_and(|(one, two)| one.0 == two.0)
            }
        };
        i32::from(equal)
    })
}
