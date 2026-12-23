//! What `src/quickjs/glue/intl_format.c` calls: the formatting of `bun_intl`, on the zones of `time_zone`.
//!
//! A zone is a handle. Below `OFFSET_ZONES` it is an identifier of `time_zone`, from there on it is a fixed offset in
//! minutes, `-23:59` being the first.

use crate::time_zone;
use bun_intl::date::DateOptions;
use bun_intl::number::NumberOptions;
use bun_intl::zone::ZoneAt;
use std::slice;

const NO_ZONE: i64 = -1;
const OFFSET_ZONES: i64 = 1 << 32;
const DAY_MINUTES: i64 = 24 * 60;

/// `+HH`, `+HHMM` or `+HH:MM`, or the same with `-`, as minutes east of UTC.
fn offset_minutes(text: &[u8]) -> Option<i64> {
    let (&sign, rest) = text.split_first()?;
    let sign = match sign {
        b'+' => 1,
        b'-' => -1,
        _ => return None,
    };
    let two = |digits: &[u8]| match digits {
        [a @ b'0'..=b'9', b @ b'0'..=b'9'] => Some(i64::from((a - b'0') * 10 + (b - b'0'))),
        _ => None,
    };
    let (hours, minutes) = match rest {
        [_, _] => (two(rest)?, 0),
        [h1, h2, b':', m1, m2] | [h1, h2, m1, m2] => (two(&[*h1, *h2])?, two(&[*m1, *m2])?),
        _ => return None,
    };
    (hours < 24 && minutes < 60).then_some(sign * (hours * 60 + minutes))
}

/// What the zone is at `ms`, with its name for the tables of `bun_intl`.
fn with_zone<R>(handle: i64, ms: f64, f: impl FnOnce(&ZoneAt) -> R) -> R {
    if handle >= OFFSET_ZONES {
        let minutes = handle - OFFSET_ZONES - DAY_MINUTES;
        return f(&ZoneAt {
            name: if minutes == 0 { b"Etc/GMT" } else { b"" },
            offset: (minutes * 60) as i32,
            is_summer: false,
        });
    }
    let (name, offset, is_summer) = time_zone::at(handle as u32, (ms as i64).div_euclid(1000));
    f(&ZoneAt {
        name,
        offset,
        is_summer,
    })
}

/// Copies `text` to `out` if it fits, and returns its length.
///
/// # Safety
/// `out` has room for `capacity` bytes.
unsafe fn give(text: &str, out: *mut u8, capacity: usize) -> usize {
    if text.len() <= capacity {
        unsafe { std::ptr::copy_nonoverlapping(text.as_ptr(), out, text.len()) };
    }
    text.len()
}

/// The entries of a list, each followed by a NUL.
fn nul_list<'a>(entries: impl Iterator<Item = &'a str>) -> String {
    entries.flat_map(|entry| [entry, "\0"]).collect()
}

/// What `format_number` writes, as type and text of every part, each followed by a NUL.
///
/// # Safety
/// `text` has `length` bytes and `out` has room for `capacity`.
#[unsafe(no_mangle)]
unsafe extern "C" fn Bun__intlNumberParts(
    options: &NumberOptions,
    text: *const u8,
    length: usize,
    out: *mut u8,
    capacity: usize,
) -> usize {
    let text = unsafe { slice::from_raw_parts(text, length) };
    let result = bun_intl::number::number_parts(options, text).into_list();
    unsafe { give(&result, out, capacity) }
}

/// What `format_date` writes, as `Bun__intlNumberParts` does it.
///
/// # Safety
/// `out` has room for `capacity` bytes.
#[unsafe(no_mangle)]
unsafe extern "C" fn Bun__intlDateParts(
    options: &DateOptions,
    ms: f64,
    zone: i64,
    out: *mut u8,
    capacity: usize,
) -> usize {
    let result = with_zone(zone, ms, |zone| {
        bun_intl::date::date_parts(options, ms, zone).into_list()
    });
    unsafe { give(&result, out, capacity) }
}

/// What `formatRange` writes, or with `is_parts` its parts: type, text and source of each, each followed by a NUL.
///
/// # Safety
/// `start` has `start_length` bytes, `end` has `end_length`, and `out` has room for `capacity`.
#[unsafe(no_mangle)]
unsafe extern "C" fn Bun__intlNumberRange(
    options: &NumberOptions,
    start: *const u8,
    start_length: usize,
    end: *const u8,
    end_length: usize,
    is_parts: bool,
    out: *mut u8,
    capacity: usize,
) -> usize {
    let (start, end) = unsafe {
        (
            slice::from_raw_parts(start, start_length),
            slice::from_raw_parts(end, end_length),
        )
    };
    let range = bun_intl::number::format_range(options, start, end);
    let result = if is_parts { range.into_list() } else { range.into_text() };
    unsafe { give(&result, out, capacity) }
}

/// What `Bun__intlNumberRange` does, for two instants.
///
/// # Safety
/// `out` has room for `capacity` bytes.
#[unsafe(no_mangle)]
unsafe extern "C" fn Bun__intlDateRange(
    options: &DateOptions,
    start: f64,
    end: f64,
    zone: i64,
    is_parts: bool,
    out: *mut u8,
    capacity: usize,
) -> usize {
    let range = with_zone(zone, start, |first| {
        with_zone(zone, end, |second| {
            bun_intl::date::date_range(options, (start, first), (end, second))
        })
    });
    let result = if is_parts { range.into_list() } else { range.into_text() };
    unsafe { give(&result, out, capacity) }
}

/// The fields that `resolvedOptions` of a date format says.
#[unsafe(no_mangle)]
extern "C" fn Bun__intlResolvedDate(options: &DateOptions, out: &mut DateOptions) {
    *out = bun_intl::date::resolved(options);
}

/// The identifier of a zone as `resolvedOptions` says it: `+03:30` for a fixed offset.
///
/// # Safety
/// `out` has room for `capacity` bytes.
#[unsafe(no_mangle)]
unsafe extern "C" fn Bun__intlZoneName(handle: i64, out: *mut u8, capacity: usize) -> usize {
    let offset = |minutes: i64| {
        let sign = if minutes < 0 { '-' } else { '+' };
        let all = minutes.unsigned_abs();
        format!("{sign}{:02}:{:02}", all / 60, all % 60)
    };
    let name = if handle >= OFFSET_ZONES {
        offset(handle - OFFSET_ZONES - DAY_MINUTES)
    } else {
        let (name, seconds, _) = time_zone::at(handle as u32, 0);
        match bun_intl::zone::canonical_name(name) {
            Some(canonical) => canonical.to_string(),
            None if name.is_empty() => offset(i64::from(seconds) / 60),
            None => String::from_utf8_lossy(name).into_owned(),
        }
    };
    unsafe { give(&name, out, capacity) }
}

/// The zones (`currencies` false) or the currencies that there are, each followed by a NUL.
///
/// # Safety
/// `out` has room for `capacity` bytes.
#[unsafe(no_mangle)]
unsafe extern "C" fn Bun__intlSupported(currencies: bool, out: *mut u8, capacity: usize) -> usize {
    let result = if currencies {
        nul_list(bun_intl::number::supported_currencies())
    } else {
        nul_list(bun_intl::zone::supported_names().iter().copied())
    };
    unsafe { give(&result, out, capacity) }
}

/// The name under this key of `bun_intl::names` in a language, `usize::MAX` if there is none.
///
/// # Safety
/// `key` has `length` bytes and `out` has room for `capacity`.
#[unsafe(no_mangle)]
unsafe extern "C" fn Bun__intlDisplayName(
    language: u8,
    key: *const u8,
    length: usize,
    out: *mut u8,
    capacity: usize,
) -> usize {
    let key = unsafe { slice::from_raw_parts(key, length) };
    bun_intl::names::display_name(language, key)
        .map_or(usize::MAX, |name| unsafe { give(name, out, capacity) })
}

/// What the root collator compares in the place of `text` for a language with its own order of letters, or `usize::MAX`
/// if the language has the root order. Returns the number of units, and writes them if they fit.
///
/// # Safety
/// `text` has `length` units, or `length` is 0, and `out` has room for `capacity`.
#[unsafe(no_mangle)]
unsafe extern "C" fn Bun__intlCollationKey(
    language: u8,
    text: *const u16,
    length: usize,
    out: *mut u16,
    capacity: usize,
) -> usize {
    let text = if length == 0 {
        &[]
    } else {
        unsafe { slice::from_raw_parts(text, length) }
    };
    let Some(key) = bun_intl::collation::key(language, text) else {
        return usize::MAX;
    };
    if key.len() <= capacity {
        unsafe { std::ptr::copy_nonoverlapping(key.as_ptr(), out, key.len()) };
    }
    key.len()
}

/// The handle of the zone with this name, -1 if there is none.
///
/// # Safety
/// `name` has `length` bytes.
#[unsafe(no_mangle)]
unsafe extern "C" fn Bun__intlZone(name: *const u8, length: usize) -> i64 {
    let name = unsafe { slice::from_raw_parts(name, length) };
    if let Some(minutes) = offset_minutes(name) {
        return OFFSET_ZONES + DAY_MINUTES + minutes;
    }
    if name.eq_ignore_ascii_case(b"z") {
        return NO_ZONE;
    }
    time_zone::resolve(name).map_or(NO_ZONE, i64::from)
}

/// The handle of the zone of `TZ` or of the system.
#[unsafe(no_mangle)]
extern "C" fn Bun__intlZoneOfProcess() -> i64 {
    i64::from(time_zone::id_of_process())
}

/// # Safety
/// `text` has `length` bytes and `out` has room for `capacity`.
#[unsafe(no_mangle)]
unsafe extern "C" fn Bun__intlFormatNumber(
    options: &NumberOptions,
    text: *const u8,
    length: usize,
    out: *mut u8,
    capacity: usize,
) -> usize {
    let text = unsafe { slice::from_raw_parts(text, length) };
    let result = bun_intl::number::format_number(options, text);
    unsafe { give(&result, out, capacity) }
}

/// # Safety
/// `code` has three bytes.
#[unsafe(no_mangle)]
unsafe extern "C" fn Bun__intlCurrencyDigits(code: *const u8) -> u8 {
    let code = unsafe { slice::from_raw_parts(code, 3) };
    bun_intl::number::currency_digits([code[0], code[1], code[2]])
}

/// `ms` is a time value of `Date` that is not `NaN`, `zone` a handle.
///
/// # Safety
/// `out` has room for `capacity` bytes.
#[unsafe(no_mangle)]
unsafe extern "C" fn Bun__intlFormatDate(
    options: &DateOptions,
    ms: f64,
    zone: i64,
    out: *mut u8,
    capacity: usize,
) -> usize {
    let result = with_zone(zone, ms, |zone| {
        bun_intl::date::format_date(options, ms, zone)
    });
    unsafe { give(&result, out, capacity) }
}

/// The name that `Date.prototype.toString` gives the zone of the process at `ms`.
///
/// # Safety
/// `out` has room for `capacity` bytes.
#[unsafe(no_mangle)]
unsafe extern "C" fn Bun__intlDateZoneName(ms: f64, out: *mut u8, capacity: usize) -> usize {
    let name = with_zone(Bun__intlZoneOfProcess(), ms, |zone| {
        bun_intl::zone::date_string_zone_name(zone)
    });
    unsafe { give(&name, out, capacity) }
}
