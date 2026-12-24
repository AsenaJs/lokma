//! `Intl.DateTimeFormat`, and `toLocaleString` of dates.

use super::locale;
use super::recent::Recent;
use super::text::{Field, Formatted, Source, with_plain_spaces};
use super::{Failed, run};
use crate::common::charstr::decimal;
use crate::common::locid::Locale;
use crate::common::memory::{
    Appendable, try_collect, try_extend, try_extend_from_slice, try_push, try_to_vec,
};
use crate::common::sorting::sort_in_place_by;
use crate::common::utypes::{
    U_ILLEGAL_ARGUMENT_ERROR, U_INVALID_STATE_ERROR, U_MEMORY_ALLOCATION_ERROR, U_UNSUPPORTED_ERROR, UErrorCode,
};
use crate::i18n::calendar::{Calendar, Field as CalendarField};
use crate::i18n::dtitvfmt::DateIntervalFormat;
use crate::i18n::dtptngen::{self, DateTimePatternGenerator};
use crate::i18n::formattedvalue::{ConstrainedFieldPosition, FormattedValue as _};
use crate::i18n::fphdlimp::FieldPositionIteratorHandler;
use crate::i18n::smpdtfmt::SimpleDateFormat;
use crate::i18n::timezone::TimeZone;
use crate::i18n::unicode::udat::*;
use crate::i18n::unicode::uformattedvalue::UFIELD_CATEGORY_DATE_INTERVAL_SPAN;
use bun_intl::date::{
    DateOptions, ERA_OF_PATTERN, HOUR12_OVER_LOCALE, HOUR_CYCLE_H11, HOUR_CYCLE_H12, HOUR_CYCLE_H23, HOUR_CYCLE_H24,
};
use std::cell::RefCell;

/// From here on the Gregorian calendar counts: before the first instant of a `Date`, because the first day of
/// `Temporal` begins before it.
const FIRST_TIME: f64 = -8.65e15;

/// A range that begins before it is written on the Gregorian calendar as a whole. In one that only ends before it, ICU
/// writes the end on the Julian calendar.
pub const GREGORIAN_CHANGE: f64 = -12_219_292_800_000.0;

/// `UDATPG_MATCH_HOUR_FIELD_LENGTH`
const MATCH_HOUR_LENGTH: dtptngen::UDateTimePatternMatchOptions = 1 << 11;

/// Text and quoted text of a pattern: the letters of fields are outside of quotes.
fn for_each_letter(pattern: &mut [u16], mut f: impl FnMut(&mut u16)) {
    let mut is_quoted = false;
    for unit in pattern {
        if *unit == u16::from(b'\'') {
            is_quoted = !is_quoted;
        } else if !is_quoted {
            f(unit);
        }
    }
}

fn cycle_of(letter: u16) -> Option<u8> {
    match u8::try_from(letter).ok()? {
        b'K' => Some(HOUR_CYCLE_H11),
        b'h' => Some(HOUR_CYCLE_H12),
        b'H' => Some(HOUR_CYCLE_H23),
        b'k' => Some(HOUR_CYCLE_H24),
        _ => None,
    }
}

fn hour_cycle_of(pattern: &mut [u16]) -> Option<u8> {
    let mut found = None;
    for_each_letter(pattern, |letter| found = found.or(cycle_of(*letter)));
    found
}

fn letter_of(cycle: u8) -> u8 {
    match cycle {
        HOUR_CYCLE_H11 => b'K',
        HOUR_CYCLE_H12 => b'h',
        HOUR_CYCLE_H24 => b'k',
        _ => b'H',
    }
}

fn set_hour_cycle(pattern: &mut [u16], cycle: u8) {
    for_each_letter(pattern, |letter| {
        if cycle_of(*letter).is_some() {
            *letter = letter_of(cycle).into();
        }
    });
}

fn is_12(cycle: u8) -> bool {
    matches!(cycle, HOUR_CYCLE_H11 | HOUR_CYCLE_H12)
}

/// What is asked of the pattern generator for these fields.
fn skeleton(options: &DateOptions) -> Vec<u16> {
    let mut skeleton = Vec::new();
    let mut add = |letter: u8, count: usize| skeleton.add_each(std::iter::repeat_n(u16::from(letter), count));
    let text = |width: u8| [0, 5, 1, 4].get(usize::from(width)).copied().unwrap_or(0);
    add(b'E', if options.weekday == 2 { 3 } else { text(options.weekday) });
    let era = match options.era {
        2 => 3,
        ERA_OF_PATTERN => 1,
        width => text(width),
    };
    add(b'G', era);
    add(b'y', options.year.into());
    add(b'M', [0, 1, 2, 5, 3, 4].get(usize::from(options.month)).copied().unwrap_or(0));
    add(b'd', options.day.into());
    let hour = match options.hour_cycle {
        0 => b'j',
        cycle if is_12(cycle) => b'h',
        _ => b'H',
    };
    add(hour, options.hour.into());
    add(b'B', text(options.day_period));
    add(b'm', options.minute.into());
    add(b's', options.second.into());
    add(b'S', options.fraction_digits.into());
    let zone = [(b'z', 0), (b'z', 1), (b'z', 4), (b'O', 1), (b'O', 4), (b'v', 1), (b'v', 4)];
    let (letter, count) = zone.get(usize::from(options.zone_name)).copied().unwrap_or((b'z', 0));
    add(letter, count);
    skeleton
}

struct Format {
    format: SimpleDateFormat,
    pattern: Vec<u16>,
}

fn pattern(options: &DateOptions, locale: &Locale, zone: &[u8]) -> Result<Vec<u16>, UErrorCode> {
    let best = |skeleton: &[u16]| DateTimePatternGenerator::create_instance(locale)?.get_best_pattern(skeleton, MATCH_HOUR_LENGTH);
    if options.date_style == 0 && options.time_style == 0 {
        if options.hour12 == HOUR12_OVER_LOCALE && options.hour != 0 {
            let mut normal = best(&skeleton(&DateOptions { hour12: 1, ..*options }))?;
            let mut width = 0;
            for_each_letter(&mut normal, |letter| width += u8::from(cycle_of(*letter).is_some()));
            let own = DateOptions { hour_cycle: 0, hour12: 0, hour: width.clamp(1, 2), ..*options };
            let mut pattern = best(&skeleton(&own))?;
            set_hour_cycle(&mut pattern, options.hour_cycle);
            return Ok(pattern);
        }
        let mut pattern = best(&skeleton(options))?;
        if options.hour_cycle != 0 && options.hour12 == 0 {
            set_hour_cycle(&mut pattern, options.hour_cycle);
        }
        return Ok(pattern);
    }
    let style = |style: u8| usize::from(style).checked_sub(1);
    let styled = SimpleDateFormat::with_styles(
        style(options.time_style),
        style(options.date_style),
        locale,
        time_zone(zone)?,
    )?;
    let mut pattern = try_to_vec(styled.to_pattern().ok_or(U_ILLEGAL_ARGUMENT_ERROR)?)?;
    if options.time_style != 0 && options.hour_cycle != 0 {
        let is_other = hour_cycle_of(&mut pattern).is_some_and(|cycle| is_12(cycle) != is_12(options.hour_cycle));
        if is_other {
            let mut skeleton = dtptngen::get_skeleton(&pattern)?;
            set_hour_cycle(&mut skeleton, if is_12(options.hour_cycle) { HOUR_CYCLE_H12 } else { HOUR_CYCLE_H23 });
            pattern = best(&skeleton)?;
        }
        if options.hour12 == 0 {
            set_hour_cycle(&mut pattern, options.hour_cycle);
        }
    }
    Ok(pattern)
}

type Key = (DateOptions, Vec<u8>);

thread_local! {
    static FORMATS: RefCell<Recent<Key, Format>> = const { RefCell::new(Recent::new()) };
    static RANGES: RefCell<Recent<Key, DateIntervalFormat>> = const { RefCell::new(Recent::new()) };
}

fn locale_of(options: &DateOptions) -> Result<Locale, UErrorCode> {
    let entry = locale::entry(options.locale).ok_or(U_UNSUPPORTED_ERROR)?;
    Ok(Locale::from_name(entry.icu))
}

/// Zones that IANA has made links in 2024. ICU has their names only under the zones that they link to.
const LINKS: [(&[u8], &str); 4] = [
    (b"CST6CDT", "America/Chicago"),
    (b"EST5EDT", "America/New_York"),
    (b"MST7MDT", "America/Denver"),
    (b"PST8PDT", "America/Los_Angeles"),
];

fn time_zone(zone: &[u8]) -> Result<TimeZone, UErrorCode> {
    let id: Vec<u16> = match LINKS.iter().find(|(link, _)| *link == zone) {
        Some((_, target)) => try_collect(target.encode_utf16())?,
        None => try_collect(zone.iter().map(|&byte| byte.into()))?,
    };
    Ok(TimeZone::create_time_zone(&id))
}

fn format_for(options: &DateOptions, zone: &[u8]) -> Result<std::rc::Rc<Format>, UErrorCode> {
    FORMATS.with_borrow_mut(|formats| {
        if let Some(format) = formats.find(|(known, known_zone)| known == options && known_zone == zone) {
            return Ok(format);
        }
        let locale = locale_of(options)?;
        let pattern = pattern(options, &locale, zone)?;
        let mut format = SimpleDateFormat::with_pattern(&pattern, &locale, time_zone(zone)?)?;
        let calendar = locale::entry(options.locale).map(|entry| entry.calendar);
        if matches!(calendar, Some("gregory" | "iso8601")) {
            match format.calendar.set_gregorian_change(FIRST_TIME) {
                Ok(()) | Err(U_UNSUPPORTED_ERROR) => {}
                Err(failure) => return Err(failure),
            }
        }
        formats.add((*options, try_to_vec(zone)?), Format { format, pattern })
    })
}

fn part_type(field: i32) -> &'static str {
    match field {
        UDAT_ERA_FIELD => "era",
        UDAT_YEAR_FIELD | UDAT_EXTENDED_YEAR_FIELD => "year",
        UDAT_RELATED_YEAR_FIELD => "relatedYear",
        UDAT_YEAR_NAME_FIELD => "yearName",
        UDAT_MONTH_FIELD | UDAT_STANDALONE_MONTH_FIELD => "month",
        UDAT_DATE_FIELD => "day",
        UDAT_HOUR_OF_DAY1_FIELD | UDAT_HOUR_OF_DAY0_FIELD | UDAT_HOUR1_FIELD | UDAT_HOUR0_FIELD => "hour",
        UDAT_MINUTE_FIELD => "minute",
        UDAT_SECOND_FIELD => "second",
        UDAT_FRACTIONAL_SECOND_FIELD => "fractionalSecond",
        UDAT_DAY_OF_WEEK_FIELD | UDAT_DOW_LOCAL_FIELD | UDAT_STANDALONE_DAY_FIELD => "weekday",
        UDAT_AM_PM_FIELD | UDAT_AM_PM_MIDNIGHT_NOON_FIELD | UDAT_FLEXIBLE_DAY_PERIOD_FIELD => "dayPeriod",
        UDAT_TIMEZONE_FIELD
        | UDAT_TIMEZONE_RFC_FIELD
        | UDAT_TIMEZONE_GENERIC_FIELD
        | UDAT_TIMEZONE_SPECIAL_FIELD
        | UDAT_TIMEZONE_LOCALIZED_GMT_OFFSET_FIELD
        | UDAT_TIMEZONE_ISO_FIELD
        | UDAT_TIMEZONE_ISO_LOCAL_FIELD => "timeZoneName",
        _ => "unknown",
    }
}

fn field((field, start, end): (i32, i32, i32)) -> Field {
    Field {
        kind: part_type(field),
        start: start as usize,
        end: end as usize,
    }
}

/// What JavaScriptCore writes for the time before the first year of a calendar, whose era ICU does not name.
#[derive(Clone, Copy, PartialEq, Eq)]
enum Before {
    Hijra,
    Martyrs,
}

impl Before {
    /// The instants are those from which on the stock `bun` 1.5.0 writes the era of the calendar, in every time zone.
    fn of(calendar: &str, ms: f64) -> Option<Self> {
        let (era, first) = match calendar {
            "islamic-tbla" => (Self::Hijra, -42_521_645_222_000.0),
            "islamic-civil" | "islamic-umalqura" => (Self::Hijra, -42_521_558_822_000.0),
            "coptic" => (Self::Martyrs, -53_184_182_822_000.0),
            _ => return None,
        };
        (ms < first).then_some(era)
    }

    /// The years before the Hijra count backwards, in the digits of ASCII, and the last of them is 0 on the first day of
    /// year 1. An era without a name has no field, and is written at the end.
    fn rewrite(self, format: &Format, ms: f64, text: &[u16], fields: Vec<Field>) -> Result<(Vec<u16>, Vec<Field>), UErrorCode> {
        let mut calendar = Calendar::clone(&format.format.calendar);
        calendar.set_time(ms)?;
        let year = 1 - calendar.get(CalendarField::ExtendedYear)?;
        let has_two_digits = format.pattern.iter().filter(|&&letter| letter == u16::from(b'y')).count() == 2;
        let last_two = year.rem_euclid(100) as u8;
        let two_digits = [b'0' + last_two / 10, b'0' + last_two % 10];
        let all_digits = decimal(year.into());
        let year: &[u8] = if has_two_digits { &two_digits } else { &all_digits };
        let mut fields = fields;
        sort_in_place_by(&mut fields, |a, b| a.start.cmp(&b.start));
        let (mut result, mut last) = (Vec::new(), 0);
        for field in &mut fields {
            try_extend_from_slice(&mut result, text.get(last..field.start).unwrap_or_default())?;
            let start = result.len();
            match (field.kind, self) {
                ("era", Self::Hijra) => try_extend(&mut result, "Before Hijra".encode_utf16())?,
                ("era", Self::Martyrs) => try_extend(&mut result, "Anno Martyrum".encode_utf16())?,
                ("year", Self::Hijra) => try_extend(&mut result, year.iter().map(|&digit| u16::from(digit)))?,
                _ => try_extend_from_slice(&mut result, text.get(field.start..field.end).unwrap_or_default())?,
            }
            last = field.end;
            (field.start, field.end) = (start, result.len());
        }
        try_extend_from_slice(&mut result, text.get(last..).unwrap_or_default())?;
        if self == Self::Martyrs && !fields.iter().any(|field| field.kind == "era") {
            if result.last() != Some(&0x20) {
                try_push(&mut result, 0x20)?;
            }
            let start = result.len();
            try_extend(&mut result, "Anno Martyrum".encode_utf16())?;
            let era = Field {
                kind: "era",
                start,
                end: result.len(),
            };
            try_push(&mut fields, era)?;
        }
        Ok((result, fields))
    }
}

/// One date. Most failures of ICU only leave the text shorter. `has_before` says whether the time before an era is written as
/// JavaScriptCore does it, which it does not do in a range.
fn one(options: &DateOptions, ms: f64, zone: &[u8], has_parts: bool, has_before: bool) -> Result<Formatted, UErrorCode> {
    let format = format_for(options, zone)?;
    let has_before = has_before && format.pattern.contains(&b'G'.into());
    let before = locale::entry(options.locale).and_then(|entry| Before::of(entry.calendar, ms)).filter(|_| has_before);
    let mut text = Vec::new();
    let mut handler = FieldPositionIteratorHandler::new();
    let has_fields = has_parts || before.is_some();
    match format.format.format(ms, &mut text, has_fields.then_some(&mut handler)) {
        Err(failure @ (U_INVALID_STATE_ERROR | U_MEMORY_ALLOCATION_ERROR)) => return Err(failure),
        _ => {}
    }
    with_plain_spaces(&mut text);
    if !has_fields {
        return Formatted::text_only(text);
    }
    let fields = handler.finish()?;
    let mut fields: Vec<Field> = try_collect(fields.iter().map(|it| field((it.field, it.start, it.limit))))?;
    if let Some(before) = before {
        (text, fields) = before.rewrite(&format, ms, &text, fields)?;
    }
    if has_parts { Formatted::new(text, fields, &[]) } else { Formatted::text_only(text) }
}

/// `FormatDateTime`, with the parts if `has_parts`. `zone` is an identifier of a time zone, or `GMT+hh:mm`.
pub fn format(options: &DateOptions, ms: f64, zone: &[u8], has_parts: bool) -> Result<Formatted, Failed> {
    run(|| one(options, ms, zone, has_parts, true))
}

/// `FormatDateTimeRange`, with the parts if `has_parts`.
pub fn range(options: &DateOptions, start: f64, end: f64, zone: &[u8], has_parts: bool) -> Result<Formatted, Failed> {
    run(|| {
        let format = RANGES.with_borrow_mut(|formats| {
            if let Some(format) = formats.find(|(known, known_zone)| known == options && known_zone == zone) {
                return Ok::<_, UErrorCode>(format);
            }
            let entry = locale::entry(options.locale).ok_or(U_UNSUPPORTED_ERROR)?;
            let mut pattern = try_to_vec(&format_for(options, zone)?.pattern)?;
            let mut skeleton = dtptngen::get_skeleton(&pattern)?;
            let mut icu = try_to_vec(entry.icu)?;
            if let Some(cycle) = hour_cycle_of(&mut pattern).filter(|_| options.hour_cycle != 0) {
                try_extend_from_slice(&mut icu, b";hours=")?;
                try_extend_from_slice(&mut icu, [b"h11", b"h12", b"h23", b"h24"].get(usize::from(cycle) - 1).copied().unwrap_or(b"h23"))?;
                set_hour_cycle(&mut skeleton, cycle);
            }
            let format = DateIntervalFormat::create_instance(&skeleton, &Locale::from_name(&icu), time_zone(zone)?)?;
            formats.add((*options, try_to_vec(zone)?), format)
        })?;
        let is_gregorian = matches!(locale::calendar(options.locale), "gregory" | "iso8601");
        let value = if start < GREGORIAN_CHANGE && is_gregorian {
            let calendar_at = |ms: f64| {
                let mut calendar = Calendar::clone(&format_for(options, zone)?.format.calendar);
                calendar.set_time(ms)?;
                calendar.complete()?;
                Ok::<_, UErrorCode>(calendar)
            };
            let (first, second) = (calendar_at(start)?, calendar_at(end)?);
            format.format_calendars_to_value(&first, &second)?
        } else {
            format.format_to_value(start, end)?
        };
        let text = value.terminated_text();
        let mut text = try_to_vec(text.strip_suffix(&[0]).unwrap_or(text))?;
        with_plain_spaces(&mut text);
        let (mut fields, mut spans) = (Vec::new(), Vec::new());
        let mut position = ConstrainedFieldPosition::default();
        while value.next_position(&mut position) {
            if position.category() == UFIELD_CATEGORY_DATE_INTERVAL_SPAN {
                let source = if position.field() == 0 { Source::Start } else { Source::End };
                try_push(&mut spans, (source, position.start() as usize..position.limit() as usize))?;
            } else {
                try_push(&mut fields, field((position.field(), position.start(), position.limit())))?;
            }
        }
        if spans.is_empty() {
            return one(options, start, zone, has_parts, false);
        }
        if !has_parts {
            return Formatted::text_only(text);
        }
        Formatted::new(text, fields, &spans)
    })
}

/// What `resolvedOptions` of a format with these options says: the widths are those of its pattern. `hour_cycle` is 0
/// for a format without an hour.
pub fn resolved(options: &DateOptions, zone: &[u8]) -> Result<DateOptions, Failed> {
    fields_of(options, zone, options.date_style != 0 || options.time_style != 0)
}

/// The fields that the pattern of the options shows, also the ones of a style.
pub fn shown_fields(options: &DateOptions, zone: &[u8]) -> Result<DateOptions, Failed> {
    fields_of(options, zone, false)
}

/// The fields of the pattern of these options, of which a styled format says only the hour cycle.
fn fields_of(options: &DateOptions, zone: &[u8], is_styled: bool) -> Result<DateOptions, Failed> {
    run(|| {
        let mut pattern = try_to_vec(&format_for(options, zone)?.pattern)?;
        let mut runs: Vec<(u16, usize)> = Vec::new();
        let mut last = 0;
        for_each_letter(&mut pattern, |letter| {
            match runs.last_mut() {
                Some((same, count)) if *same == *letter && last == *letter => *count += 1,
                _ => runs.add((*letter, 1)),
            }
            last = *letter;
        });
        let mut result = DateOptions {
            date_style: options.date_style,
            time_style: options.time_style,
            locale: options.locale,
            ..DateOptions::default()
        };
        for (letter, count) in runs {
            let text = match count {
                5 => 1,
                4 => 3,
                _ => 2,
            };
            let number = count.min(2) as u8;
            if let Some(cycle) = cycle_of(letter) {
                result.hour_cycle = cycle;
                if !is_styled {
                    result.hour = number;
                }
            }
            if is_styled {
                continue;
            }
            match u8::try_from(letter).unwrap_or(0) {
                b'G' => result.era = text,
                b'E' | b'c' | b'e' => result.weekday = text,
                b'y' => result.year = if count == 2 { 2 } else { 1 },
                b'M' | b'L' => result.month = [1, 1, 2, 4, 5, 3].get(count).copied().unwrap_or(4),
                b'd' => result.day = number,
                b'B' => result.day_period = text,
                b'm' => result.minute = number,
                b's' => result.second = number,
                b'S' => result.fraction_digits = count.min(3) as u8,
                b'z' => result.zone_name = if count == 4 { 2 } else { 1 },
                b'O' => result.zone_name = if count == 4 { 4 } else { 3 },
                b'v' => result.zone_name = if count == 4 { 6 } else { 5 },
                _ => {}
            }
        }
        Ok(result)
    })
}
