//! What `toLocaleString` and `Intl.DateTimeFormat` ask of a `Temporal` object (`src/quickjs/glue/intl_temporal.h`).

use bun_jsc::{JSGlobalObject, JSValue, JsResult, TemporalType};
use bun_time_zone::Date;
use temporal_rs::options::DisplayCalendar;
use temporal_rs::Calendar;

use crate::convert;
use crate::duration::Duration;
use crate::instant::Instant;
use crate::plain_date::PlainDate;
use crate::plain_date_time::PlainDateTime;
use crate::plain_month_day::PlainMonthDay;
use crate::plain_time::PlainTime;
use crate::plain_year_month::PlainYearMonth;
use crate::zoned_date_time::ZonedDateTime;
use crate::provider::Zones;

unsafe extern "C" {
    fn lk_temporal_to_locale_string(
        global: *mut JSGlobalObject,
        value: JSValue,
        locales: JSValue,
        options: JSValue,
    ) -> JSValue;
}

/// `toLocaleString` of the class that `value` is of, which the caller has checked. The `unsafe` call borrows values that
/// are live for its length.
pub(crate) fn to_locale_string(
    g: &JSGlobalObject,
    value: JSValue,
    locales: JSValue,
    options: JSValue,
) -> JsResult<JSValue> {
    let text = unsafe { lk_temporal_to_locale_string(g.as_ptr(), value, locales, options) };
    convert::checked(g, text)
}

/// `intl_temporal.h` has the same struct. The texts end with a NUL.
#[repr(C)]
pub struct TemporalForFormat {
    ms: f64,
    calendar: [u8; 24],
    zone: [u8; 64],
}

fn copy<const N: usize>(to: &mut [u8; N], text: &str) {
    let length = text.len().min(N - 1);
    to[..length].copy_from_slice(&text.as_bytes()[..length]);
    to[length] = 0;
}

/// The wall clock as if it were UTC, in nanoseconds.
fn wall(year: i64, month: u8, day: u8, time: (u8, u8, u8, u16, u16, u16)) -> i128 {
    let days = Date { year, month: month.into(), day: day.into() }.days();
    let (hour, minute, second, millisecond, microsecond, nanosecond) = time;
    let seconds = i128::from(days) * 86_400 + i128::from(hour) * 3600 + i128::from(minute) * 60 + i128::from(second);
    seconds * 1_000_000_000
        + i128::from(millisecond) * 1_000_000
        + i128::from(microsecond) * 1000
        + i128::from(nanosecond)
}

const NOON: (u8, u8, u8, u16, u16, u16) = (12, 0, 0, 0, 0, 0);

/// The year, month and day that a `PlainYearMonth` has in the ISO calendar.
fn reference_date(text: &str) -> Option<(i64, u8, u8)> {
    let mut parts = text.split('[').next()?.rsplitn(3, '-');
    let day = parts.next()?.parse().ok()?;
    let month = parts.next()?.parse().ok()?;
    let year = parts.next()?.parse().ok()?;
    Some((year, month, day))
}

/// The kind of `value`, `TemporalType::None` if it is not of `Temporal`. For every kind but a `Duration` it fills `out`:
/// the time that is formatted, rounded towards zero, the calendar, and the time zone of a `ZonedDateTime`.
#[unsafe(no_mangle)]
pub extern "C" fn Bun__Temporal__forFormat(value: JSValue, out: &mut TemporalForFormat) -> u8 {
    *out = TemporalForFormat { ms: 0.0, calendar: [0; 24], zone: [0; 64] };
    if !value.is_object() {
        return TemporalType::None as u8;
    }
    let (kind, nanoseconds) = if let Some(instant) = value.as_class_ref::<Instant>() {
        (TemporalType::Instant, instant.get().as_i128())
    } else if let Some(zoned) = value.as_class_ref::<ZonedDateTime>() {
        let zoned = &zoned.0;
        copy(&mut out.calendar, zoned.calendar().identifier());
        let Ok(zone) = zoned.time_zone().identifier_with_provider(&Zones) else {
            return TemporalType::None as u8;
        };
        copy(&mut out.zone, &zone);
        (TemporalType::ZonedDateTime, zoned.epoch_nanoseconds().as_i128())
    } else if let Some(date_time) = value.as_class_ref::<PlainDateTime>() {
        let it = &date_time.0;
        copy(&mut out.calendar, it.calendar().identifier());
        let time = (it.hour(), it.minute(), it.second(), it.millisecond(), it.microsecond(), it.nanosecond());
        (TemporalType::PlainDateTime, wall(it.iso_year().into(), it.iso_month(), it.iso_day(), time))
    } else if let Some(date) = value.as_class_ref::<PlainDate>() {
        copy(&mut out.calendar, date.0.calendar().identifier());
        let iso = date.0.with_calendar(Calendar::default());
        (TemporalType::PlainDate, wall(iso.year().into(), iso.month(), iso.day(), NOON))
    } else if let Some(time) = value.as_class_ref::<PlainTime>() {
        let it = time.0;
        let time = (it.hour(), it.minute(), it.second(), it.millisecond(), it.microsecond(), it.nanosecond());
        (TemporalType::PlainTime, wall(1970, 1, 1, time))
    } else if let Some(year_month) = value.as_class_ref::<PlainYearMonth>() {
        copy(&mut out.calendar, year_month.0.calendar().identifier());
        let text = year_month.0.to_ixdtf_string(DisplayCalendar::Always);
        let Some((year, month, day)) = reference_date(&text) else {
            return TemporalType::None as u8;
        };
        (TemporalType::PlainYearMonth, wall(year, month, day, NOON))
    } else if let Some(month_day) = value.as_class_ref::<PlainMonthDay>() {
        copy(&mut out.calendar, month_day.0.calendar().identifier());
        let iso = &month_day.0.iso;
        (TemporalType::PlainMonthDay, wall(iso.year.into(), iso.month, iso.day, NOON))
    } else if value.is::<Duration>() {
        return TemporalType::Duration as u8;
    } else {
        return TemporalType::None as u8;
    };
    out.ms = (nanoseconds / 1_000_000) as f64;
    kind as u8
}
