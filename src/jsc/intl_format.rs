//! What `src/quickjs/glue/intl_format.c` calls: the formatting of `bun_intl`, on the zones of `time_zone`.
//!
//! A zone is a handle. Below `OFFSET_ZONES` it is an identifier of `time_zone`, from there on it is a fixed offset in
//! minutes, `-23:59` being the first.

#[path = "intl_languages.rs"]
mod languages;

use crate::time_zone;
use bun_core::strings;
use bun_icu::lokma::locale::{Keywords, OWN, Request};
use bun_icu::lokma::number::Value;
use bun_icu::lokma::text::Formatted;
use bun_icu::lokma::{self, Failed};
use bun_intl::date::DateOptions;
use bun_intl::number::NumberOptions;
use bun_intl::zone::ZoneAt;
use std::ffi::{CStr, c_char};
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

/// Whether `bun_intl` has what these options ask for. Its tables are English, on the Gregorian calendar.
fn is_own(locale: u32) -> bool {
    (locale == 0 || locale & OWN != 0) && !languages::reads_files()
}

/// A text of a number for ICU, in the place that `doubles` has a bit for.
fn value(text: &[u8], doubles: u8, place: u8) -> Value<'_> {
    Value {
        text,
        is_double: doubles >> place & 1 != 0,
    }
}

/// ICU refuses to round to steps where a number has too many digits.
fn is_own_number(options: &NumberOptions) -> bool {
    is_own(options.locale) && options.rounding_increment <= 1
}

fn is_own_date(options: &DateOptions) -> bool {
    is_own(options.locale) && options.zone_name <= LAST_OWN_ZONE_NAME
}

/// `shortGeneric` and `longGeneric` are after it.
const LAST_OWN_ZONE_NAME: u8 = 4;

/// What `give` answers for a text that ICU could not make.
const FAILED: usize = usize::MAX;

/// A zone of files that replace the data of ICU, as `time_zone` uses it.
struct FromData(lokma::info::ZoneRules);

impl bun_time_zone::Source for FromData {
    fn offset_at(&self, time: i64) -> i32 {
        self.0.offset_at(time).0
    }

    fn is_summer_at(&self, time: i64) -> bool {
        self.0.offset_at(time).1
    }

    fn change_after(&self, time: i64) -> Option<i64> {
        self.0.change_after(time)
    }

    fn change_before(&self, time: i64) -> Option<i64> {
        self.0.change_before(time)
    }
}

/// Whether `ICU_DATA` or `ICU_TIMEZONE_FILES_DIR` names files whose zones this program can follow. A program without the data
/// of English, which was trimmed or cut for other languages, stays with the zones of the system, as one without ICU does, and
/// says so where such a file is.
pub(crate) fn reads_files() -> bool {
    if !languages::reads_files() {
        return false;
    }
    let has_english = languages::has_data(b"en");
    if !has_english {
        bun_icu::say_once_which_files_are_ignored();
    }
    has_english
}

/// As `time_zone::zone_of_files`, but it makes the zone each time: `time_zone` keeps them.
pub(crate) fn rules_from_files(name: &[u8]) -> Option<Option<(String, bun_time_zone::Zone)>> {
    if !reads_files() {
        return None;
    }
    let find = || {
        let (spelled, rules) = lokma::info::zone_rules(name).ok()??;
        Some((spelled, bun_time_zone::Zone::of_source(Box::leak(Box::new(FromData(rules))))))
    };
    Some(languages::with_icu(find))
}

/// What `Date` adds to UTC at `time`, in milliseconds since 1970, if `ICU_DATA` or `ICU_TIMEZONE_FILES_DIR` names files.
/// Without them the C library answers, and this says `false`.
#[unsafe(no_mangle)]
extern "C" fn Bun__offsetFromZoneFiles(time: i64, seconds: &mut i32) -> bool {
    if !reads_files() {
        return false;
    }
    let Some(zone) = time_zone::zone_of_process() else {
        return false;
    };
    *seconds = zone.offset_at(time.div_euclid(1000));
    true
}

/// The identifier of a zone for ICU: its name, or `GMT+03:30`.
fn icu_zone(zone: &ZoneAt) -> Vec<u8> {
    if let Some(name) = bun_intl::zone::canonical_name(zone.name) {
        return name.as_bytes().to_vec();
    }
    if !zone.name.is_empty() && languages::reads_files() {
        return zone.name.to_vec();
    }
    if !zone.name.is_empty() && !strings::contains_char(zone.name, b'/') {
        return zone.name.to_ascii_uppercase();
    }
    let minutes = zone.offset.unsigned_abs() / 60;
    let sign = if zone.offset < 0 { '-' } else { '+' };
    format!("GMT{sign}{:02}:{:02}", minutes / 60, minutes % 60).into_bytes()
}

/// `give` for a text of ICU, or for its parts.
///
/// # Safety
/// As for `give`.
unsafe fn give_formatted(
    result: Result<Formatted, Failed>,
    parts: Option<bool>,
    out: *mut u8,
    capacity: usize,
) -> usize {
    let Ok(result) = result else {
        return FAILED;
    };
    let text = match parts {
        Some(has_source) => result.into_list(has_source),
        None => result.into_text(),
    };
    unsafe { give(&text, out, capacity) }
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

/// A number with a unit. A build can leave out what only units need.
#[inline(never)]
fn format_unit(options: &NumberOptions, text: &[u8]) -> String {
    bun_removable_features::removable_definition!(IntlUnits, format_unit);
    bun_intl::number::format_number(options, text)
}

/// The same with the data of ICU. The guard is outside of the one of ICU: a function that is always there and calls ICU by
/// itself would keep all its data in every program.
#[inline(never)]
fn format_unit_with_icu(language: &[u8], options: &NumberOptions, value: Value<'_>) -> Option<Result<Formatted, Failed>> {
    bun_removable_features::removable_definition!(IntlUnits, format_unit_with_icu);
    languages::ask_icu(language, || lokma::number::format(options, value, false))
}

/// An answer of `lokma::ask`, or `None` if ICU or the language was left out.
type Answer = Option<Option<Vec<u16>>>;

#[inline(never)]
fn ask_for_name(language: &[u8], texts: &[&[u16]]) -> Answer {
    bun_removable_features::removable_definition!(IntlDisplayNames, ask_for_name);
    languages::ask_icu(language, || lokma::ask::ask(lokma::ask::NAME, texts))
}

#[inline(never)]
fn ask_for_segments(language: &[u8], texts: &[&[u16]]) -> Answer {
    bun_removable_features::removable_definition!(IntlSegmenter, ask_for_segments);
    languages::ask_icu(language, || lokma::ask::ask(lokma::ask::SEGMENT, texts))
}

/// Lists, plurals and relative times.
#[inline(never)]
fn ask_for_words(question: u8, language: &[u8], texts: &[&[u16]]) -> Answer {
    bun_removable_features::removable_definition!(IntlOther, ask_for_words);
    languages::ask_icu(language, || lokma::ask::ask(question, texts))
}

/// What `format_number` writes, as type and text of every part, each followed by a NUL.
///
/// # Safety
/// `text` has `length` bytes and `out` has room for `capacity`.
#[inline(never)]
#[unsafe(no_mangle)]
unsafe extern "C" fn Bun__intlNumberParts(
    options: &NumberOptions,
    text: *const u8,
    length: usize,
    is_double: bool,
    out: *mut u8,
    capacity: usize,
) -> usize {
    bun_removable_features::removable_definition!(IntlNumberFormat, Bun__intlNumberParts);
    let text = unsafe { slice::from_raw_parts(text, length) };
    if !is_own_number(options) {
        let language = languages::language_of_locale(options.locale);
        let Some(result) = languages::ask_icu(language, || lokma::number::format(options, value(text, is_double.into(), 0), true)) else {
            return FAILED;
        };
        return unsafe { give_formatted(result, Some(false), out, capacity) };
    }
    let result = bun_intl::number::number_parts(options, text).into_list();
    unsafe { give(&result, out, capacity) }
}

/// What `format_date` writes, as `Bun__intlNumberParts` does it.
///
/// # Safety
/// `out` has room for `capacity` bytes.
#[inline(never)]
#[unsafe(no_mangle)]
unsafe extern "C" fn Bun__intlDateParts(
    options: &DateOptions,
    ms: f64,
    zone: i64,
    out: *mut u8,
    capacity: usize,
) -> usize {
    bun_removable_features::removable_definition!(IntlDateTimeFormat, Bun__intlDateParts);
    if !is_own_date(options) {
        let language = languages::language_of_locale(options.locale);
        let format = || with_zone(zone, ms, |zone| lokma::date::format(options, ms, &icu_zone(zone), true));
        let Some(result) = languages::ask_icu(language, format) else {
            return FAILED;
        };
        return unsafe { give_formatted(result, Some(false), out, capacity) };
    }
    let result = with_zone(zone, ms, |zone| {
        bun_intl::date::date_parts(options, ms, zone).into_list()
    });
    unsafe { give(&result, out, capacity) }
}

/// `doubles` has bit 0 for a start and bit 1 for an end that comes from a Number, and not from a `BigInt` or a String.
/// What `formatRange` writes, or with `is_parts` its parts: type, text and source of each, each followed by a NUL.
///
/// # Safety
/// `start` has `start_length` bytes, `end` has `end_length`, and `out` has room for `capacity`.
#[inline(never)]
#[unsafe(no_mangle)]
unsafe extern "C" fn Bun__intlNumberRange(
    options: &NumberOptions,
    start: *const u8,
    start_length: usize,
    end: *const u8,
    end_length: usize,
    doubles: u8,
    is_parts: bool,
    out: *mut u8,
    capacity: usize,
) -> usize {
    bun_removable_features::removable_definition!(IntlNumberFormat, Bun__intlNumberRange);
    let (start, end) = unsafe {
        (
            slice::from_raw_parts(start, start_length),
            slice::from_raw_parts(end, end_length),
        )
    };
    if !is_own_number(options) {
        let language = languages::language_of_locale(options.locale);
        let Some(result) = languages::ask_icu(language, || lokma::number::range(options, value(start, doubles, 0), value(end, doubles, 1), is_parts)) else {
            return FAILED;
        };
        return unsafe { give_formatted(result, is_parts.then_some(true), out, capacity) };
    }
    let range = bun_intl::number::format_range(options, start, end);
    let result = if is_parts { range.into_list() } else { range.into_text() };
    unsafe { give(&result, out, capacity) }
}

/// What `Bun__intlNumberRange` does, for two instants.
///
/// # Safety
/// `out` has room for `capacity` bytes.
#[inline(never)]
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
    bun_removable_features::removable_definition!(IntlDateTimeFormat, Bun__intlDateRange);
    let language = languages::language_of_locale(options.locale);
    let is_before_gregorian = start.min(end) < lokma::date::GREGORIAN_CHANGE;
    if !is_own_date(options) || is_before_gregorian && languages::has_data(language) {
        let format = || {
            with_zone(zone, start, |zone| {
                lokma::date::range(options, start, end, &icu_zone(zone), is_parts)
            })
        };
        let Some(result) = languages::ask_icu(language, format) else {
            return FAILED;
        };
        return unsafe { give_formatted(result, is_parts.then_some(true), out, capacity) };
    }
    let range = with_zone(zone, start, |first| {
        with_zone(zone, end, |second| {
            bun_intl::date::date_range(options, (start, first), (end, second))
        })
    });
    let result = if is_parts { range.into_list() } else { range.into_text() };
    unsafe { give(&result, out, capacity) }
}

/// The fields that `resolvedOptions` of a date format says. False if ICU could not make the format.
#[unsafe(no_mangle)]
extern "C" fn Bun__intlResolvedDate(options: &DateOptions, zone: i64, out: &mut DateOptions) -> bool {
    if is_own_date(options) {
        *out = bun_intl::date::resolved(options);
        return true;
    }
    let language = languages::language_of_locale(options.locale);
    let resolve = || with_zone(zone, 0.0, |zone| lokma::date::resolved(options, &icu_zone(zone)));
    match languages::ask_icu(language, resolve) {
        Some(Ok(resolved)) => {
            *out = resolved;
            true
        }
        _ => false,
    }
}

/// The fields that the date style of a format shows, for a `Temporal` type that has only a part of them. False if ICU
/// could not make the format.
#[unsafe(no_mangle)]
extern "C" fn Bun__intlStyleFields(options: &DateOptions, zone: i64, out: &mut DateOptions) -> bool {
    if is_own_date(options) {
        *out = bun_intl::date::shown_fields(options);
        return true;
    }
    let language = languages::language_of_locale(options.locale);
    let fields = || with_zone(zone, 0.0, |zone| lokma::date::shown_fields(options, &icu_zone(zone)));
    match languages::ask_icu(language, fields) {
        Some(Ok(fields)) => {
            *out = fields;
            true
        }
        _ => false,
    }
}

/// What a list of locales is asked for: `lokma::locale::Request`. The texts end with a NUL.
#[repr(C)]
struct LocaleRequest {
    /// Tags, each followed by a NUL.
    tags: *const u8,
    length: usize,
    numbering: *const c_char,
    calendar: *const c_char,
    /// 0 none, 1 those of numbers, 2 those of dates.
    keywords: u8,
    hour_cycle: u8,
    has_hour12: bool,
}

/// The number of the locale that a request gets, with the hour cycle that a keyword or an option says in `hour_cycle`.
/// `u32::MAX` if ICU could not say it.
///
/// # Safety
/// The texts of `request` are what `LocaleRequest` says.
#[unsafe(no_mangle)]
unsafe extern "C" fn Bun__intlResolveLocale(request: &LocaleRequest, hour_cycle: &mut u8) -> u32 {
    let (tags, numbering, calendar) = unsafe {
        (
            if request.length == 0 { &[][..] } else { slice::from_raw_parts(request.tags, request.length) },
            CStr::from_ptr(request.numbering).to_bytes(),
            CStr::from_ptr(request.calendar).to_bytes(),
        )
    };
    let tag = languages::first_tag(tags);
    if !tag.is_empty() && languages::is_english(tag) && numbering.is_empty() && calendar.is_empty() && !languages::reads_files() {
        *hour_cycle = request.hour_cycle;
        return lokma::locale::english(tag != b"en");
    }
    let keywords = match request.keywords {
        0 => Keywords::None,
        1 => Keywords::Numbers,
        _ => Keywords::Dates,
    };
    let language = languages::language_asked(tags);
    let resolve = || {
        lokma::locale::resolve(Request {
            tags,
            keywords,
            numbering,
            calendar,
            hour_cycle: request.hour_cycle,
            has_hour12: request.has_hour12,
        })
    };
    match languages::ask_icu(&language, resolve) {
        Some(Ok((id, cycle))) if languages::has_locale(id) => {
            *hour_cycle = cycle;
            id
        }
        _ => u32::MAX,
    }
}

/// What `resolvedOptions` says of a locale: its tag (0), its digits or for a collator its collation (1), or its calendar (2).
///
/// # Safety
/// `out` has room for `capacity` bytes.
#[unsafe(no_mangle)]
unsafe extern "C" fn Bun__intlLocaleText(id: u32, what: u8, out: *mut u8, capacity: usize) -> usize {
    let text = match what {
        0 => lokma::locale::tag(id),
        1 => lokma::locale::numbering(id),
        _ => lokma::locale::calendar(id),
    };
    unsafe { give(text, out, capacity) }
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

/// The zones (0), the currencies (1), the calendars (2), the numbering systems (3) or the collations (4) that there are, each followed by a
/// NUL.
///
/// # Safety
/// `out` has room for `capacity` bytes.
#[unsafe(no_mangle)]
unsafe extern "C" fn Bun__intlSupported(kind: u8, out: *mut u8, capacity: usize) -> usize {
    let result = match kind {
        0 if !languages::reads_files() => nul_list(bun_intl::zone::supported_names().iter().copied()),
        1 => nul_list(bun_intl::number::supported_currencies()),
        _ => {
            let names = languages::ask_icu(b"en", || match kind {
                0 => lokma::info::zones(),
                2 => lokma::locale::supported_calendars(),
                3 => lokma::locale::supported_numbering_systems(),
                _ => lokma::collation::supported_collations(),
            });
            match names {
                Some(Ok(names)) => nul_list(names.iter().map(String::as_str)),
                _ => return FAILED,
            }
        }
    };
    unsafe { give(&result, out, capacity) }
}

/// The canonical form of a tag, of no bytes if ICU refuses it. `FAILED` if ICU was left out.
///
/// # Safety
/// `tag` has `length` bytes and `out` has room for `capacity`.
#[unsafe(no_mangle)]
unsafe extern "C" fn Bun__intlCanonicalTag(tag: *const u8, length: usize, out: *mut u8, capacity: usize) -> usize {
    let tag = unsafe { slice::from_raw_parts(tag, length) };
    if !languages::has_icu() {
        return FAILED;
    }
    let canonical = languages::with_icu(|| lokma::locale::canonical_tag(tag));
    unsafe { give(&canonical, out, capacity) }
}

/// Whether there is a locale for `tag`, or for a shorter one that it begins with, or with `is_collator` a collator.
///
/// # Safety
/// `tag` has `length` bytes.
#[unsafe(no_mangle)]
unsafe extern "C" fn Bun__intlIsSupported(tag: *const u8, length: usize, is_collator: bool) -> bool {
    let tag = unsafe { slice::from_raw_parts(tag, length) };
    if languages::is_english(tag) && !languages::reads_files() {
        return true;
    }
    let is_supported = || {
        if is_collator { lokma::collation::is_supported(tag) } else { lokma::locale::is_supported(tag) }
    };
    languages::ask_icu(languages::language_of(tag), is_supported) == Some(true)
}

/// The name under this key of `bun_intl::names`, `usize::MAX` if there is none.
///
/// # Safety
/// `key` has `length` bytes and `out` has room for `capacity`.
#[unsafe(no_mangle)]
unsafe extern "C" fn Bun__intlDisplayName(
    key: *const u8,
    length: usize,
    out: *mut u8,
    capacity: usize,
) -> usize {
    let key = unsafe { slice::from_raw_parts(key, length) };
    bun_intl::names::display_name(key)
        .map_or(usize::MAX, |name| unsafe { give(name, out, capacity) })
}

/// What `collation.c` asks for: `lokma::collation::Request`. The collation ends with a NUL.
#[repr(C)]
struct CollatorRequest {
    tags: *const u8,
    length: usize,
    collation: *const c_char,
    is_search: bool,
    is_numeric: i8,
    case_first: i8,
}

/// Which collator a list of locales and the options of `Intl.Collator` get. False if ICU could not say it.
///
/// # Safety
/// The texts of `request` are what `CollatorRequest` says.
#[unsafe(no_mangle)]
unsafe extern "C" fn Bun__intlResolveCollator(request: &CollatorRequest, out: &mut lokma::collation::Resolved) -> bool {
    let (tags, collation) = unsafe {
        (
            if request.length == 0 { &[][..] } else { slice::from_raw_parts(request.tags, request.length) },
            CStr::from_ptr(request.collation).to_bytes(),
        )
    };
    let tag = languages::first_tag(tags);
    let has_default = tag.is_empty() && collation.is_empty();
    if languages::is_english(tag) && !has_default && !matches!(collation, b"emoji" | b"eor") && !languages::reads_files() {
        *out = lokma::collation::Resolved {
            locale: lokma::locale::english_collator(tag != b"en"),
            is_numeric: request.is_numeric > 0,
            case_first: request.case_first.max(0),
            ignores_punctuation: false,
        };
        return true;
    }
    let language = languages::language_asked(tags);
    let resolve = || {
        lokma::collation::resolve(&lokma::collation::Request {
            tags,
            collation,
            is_search: request.is_search,
            is_numeric: request.is_numeric,
            case_first: request.case_first,
        })
    };
    match languages::ask_icu(&language, resolve) {
        Some(Ok(resolved)) if languages::has_locale(resolved.locale) => {
            *out = resolved;
            true
        }
        _ => false,
    }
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
    if reads_files() && !matches!(languages::with_icu(|| lokma::info::has_zone(name)), Ok(true)) {
        return NO_ZONE;
    }
    time_zone::resolve(name).map_or(NO_ZONE, i64::from)
}

/// The handle of the zone of `TZ` or of the system.
#[unsafe(no_mangle)]
extern "C" fn Bun__intlZoneOfProcess() -> i64 {
    i64::from(time_zone::id_of_process())
}

/// Says once that nobody can tell whether `name` stands for a zone, in an executable whose cut left the data of ICU out. The zone
/// stays as it was then.
#[cold]
fn say_alias_is_unknown(name: &str) {
    static IS_SAID: std::sync::atomic::AtomicBool = std::sync::atomic::AtomicBool::new(false);
    let zone = name.replace(':', "/");
    if bun_removable_features::is_cut()
        && bun_intl::zone::canonical_name(zone.as_bytes()) == Some(zone.as_str())
        && !IS_SAID.swap(true, std::sync::atomic::Ordering::Relaxed)
    {
        bun_core::output::File::stderr().write_fmt(format_args!(
            "lokma: what says whether TZ={name} is another name of a time zone was left out of this executable, and the time zone stays as it was. To keep it, build with --keep=locale:en, or write {zone}\n"
        ));
    }
}

/// The zone that a name stands for which was written with `:` in the place of `/`: ICU takes only other names of zones
/// written that way, and the case of the letters counts. Writes the IANA name of the zone to `out` and returns its length,
/// or 0 if the name is no such name or `out` is too small.
///
/// # Safety
/// `name` has `length` bytes and `out` has room for `capacity`.
#[unsafe(no_mangle)]
unsafe extern "C" fn Bun__timeZoneOfAlias(name: *const u8, length: usize, out: *mut u8, capacity: usize) -> usize {
    let name = unsafe { slice::from_raw_parts(name, length) };
    let Ok(name) = core::str::from_utf8(name) else {
        return 0;
    };
    if !languages::has_icu() {
        say_alias_is_unknown(name);
        return 0;
    }
    match languages::with_icu(|| lokma::info::zone_of_alias(name)) {
        Ok(Some(zone)) if zone.len() < capacity => unsafe { give(&zone, out, capacity) },
        _ => 0,
    }
}

/// # Safety
/// `text` has `length` bytes and `out` has room for `capacity`.
#[inline(never)]
#[unsafe(no_mangle)]
unsafe extern "C" fn Bun__intlFormatNumber(
    options: &NumberOptions,
    text: *const u8,
    length: usize,
    is_double: bool,
    out: *mut u8,
    capacity: usize,
) -> usize {
    bun_removable_features::removable_definition!(IntlNumberFormat, Bun__intlFormatNumber);
    let text = unsafe { slice::from_raw_parts(text, length) };
    if !is_own_number(options) {
        let language = languages::language_of_locale(options.locale);
        let value = value(text, is_double.into(), 0);
        let result = match options.style {
            bun_intl::number::STYLE_UNIT => format_unit_with_icu(language, options, value),
            _ => languages::ask_icu(language, || lokma::number::format(options, value, false)),
        };
        let Some(result) = result else {
            return FAILED;
        };
        return unsafe { give_formatted(result, None, out, capacity) };
    }
    let result = match options.style {
        bun_intl::number::STYLE_UNIT => format_unit(options, text),
        _ => bun_intl::number::format_number(options, text),
    };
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
#[inline(never)]
#[unsafe(no_mangle)]
unsafe extern "C" fn Bun__intlFormatDate(
    options: &DateOptions,
    ms: f64,
    zone: i64,
    out: *mut u8,
    capacity: usize,
) -> usize {
    bun_removable_features::removable_definition!(IntlDateTimeFormat, Bun__intlFormatDate);
    if !is_own_date(options) {
        let language = languages::language_of_locale(options.locale);
        let format = || with_zone(zone, ms, |zone| lokma::date::format(options, ms, &icu_zone(zone), false));
        let Some(result) = languages::ask_icu(language, format) else {
            return FAILED;
        };
        return unsafe { give_formatted(result, None, out, capacity) };
    }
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

/// A text of JavaScript in UTF-16. `intl_object.c` has the same struct.
#[repr(C)]
struct AskedText {
    units: *const u16,
    length: usize,
}

/// What `lokma::ask` answers to a question of `src/js/internal/intl.ts`, `usize::MAX` if there is no answer. Returns the
/// number of units, and writes them if they fit.
///
/// # Safety
/// `texts` has `count` texts, each of its length, and `out` has room for `capacity` units.
#[unsafe(no_mangle)]
unsafe extern "C" fn Bun__intlAsk(
    question: u8,
    texts: *const AskedText,
    count: usize,
    out: *mut u16,
    capacity: usize,
) -> usize {
    let texts: Vec<&[u16]> = unsafe { slice::from_raw_parts(texts, count) }
        .iter()
        .map(|text| unsafe { slice::from_raw_parts(text.units, text.length) })
        .collect();
    if question == lokma::ask::REPLACED {
        let is_replaced = languages::has_icu() && languages::with_icu(|| lokma::ask::ask(question, &texts)).is_some();
        return if is_replaced { 0 } else { FAILED };
    }
    let first = texts.first().map_or_else(Vec::new, |text| String::from_utf16_lossy(text).into_bytes());
    let number = core::str::from_utf8(&first).ok().and_then(|text| text.parse().ok());
    let language = match number {
        Some(id) => languages::language_of_locale(id).into(),
        None => languages::language_asked(&first),
    };
    let answer = match question {
        lokma::ask::NAME => ask_for_name(&language, &texts),
        lokma::ask::SEGMENT => ask_for_segments(&language, &texts),
        lokma::ask::PLURAL | lokma::ask::PLURAL_CATEGORIES | lokma::ask::LIST | lokma::ask::RELATIVE => {
            ask_for_words(question, &language, &texts)
        }
        _ => languages::ask_icu(&language, || lokma::ask::ask(question, &texts)),
    };
    let Some(Some(answer)) = answer else {
        return FAILED;
    };
    if question == lokma::ask::RESOLVE {
        let digits = answer.iter().map_while(|&unit| char::from_digit(u32::from(unit).wrapping_sub(0x30), 10));
        let id = digits.collect::<String>().parse().unwrap_or(0);
        if !languages::has_locale(id) {
            return FAILED;
        }
    }
    if answer.len() <= capacity {
        unsafe { std::ptr::copy_nonoverlapping(answer.as_ptr(), out, answer.len()) };
    }
    answer.len()
}
