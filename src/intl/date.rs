//! `FormatDateTime` of ECMA-402 for `en-US`, on the proleptic Gregorian calendar.
//!
//! A pattern is text with fields in braces: `{EEEE}, {MMMM} {d}, {y}`.

use crate::parts::Parts;
use crate::tables;
use crate::zone::{NAME_LONG, NAME_SHORT, ZoneAt, name_of};
use bun_time_zone::{Date, weekday_of_day};
use std::fmt::Write as _;

pub const HOUR_CYCLE_H11: u8 = 1;
pub const HOUR_CYCLE_H12: u8 = 2;
pub const HOUR_CYCLE_H23: u8 = 3;
pub const HOUR_CYCLE_H24: u8 = 4;

pub const STYLE_FULL: u8 = 1;
pub const STYLE_LONG: u8 = 2;
pub const STYLE_MEDIUM: u8 = 3;
pub const STYLE_SHORT: u8 = 4;

/// 0 is "not asked for". `era`, `weekday` and `day_period`: 1 narrow, 2 short, 3 long. `year`, `day`, `hour`, `minute`
/// and `second`: 1 numeric, 2 two digits. `month`: 1 numeric, 2 two digits, 3 narrow, 4 short, 5 long.
/// `intl_format.c` has the same struct.
#[repr(C)]
#[derive(Clone, Copy, Default)]
pub struct DateOptions {
    pub era: u8,
    pub weekday: u8,
    pub year: u8,
    pub month: u8,
    pub day: u8,
    pub hour: u8,
    pub minute: u8,
    pub second: u8,
    pub day_period: u8,
    pub fraction_digits: u8,
    pub zone_name: u8,
    /// 0 is the one of the language, `h12`.
    pub hour_cycle: u8,
    pub date_style: u8,
    pub time_style: u8,
}

const MONTHS: [&str; 12] = [
    "January",
    "February",
    "March",
    "April",
    "May",
    "June",
    "July",
    "August",
    "September",
    "October",
    "November",
    "December",
];

const WEEKDAYS: [&str; 7] = [
    "Sunday",
    "Monday",
    "Tuesday",
    "Wednesday",
    "Thursday",
    "Friday",
    "Saturday",
];

const DATE_PATTERNS: usize = 864;

/// The fields of an instant as the clocks of a zone show it.
struct Fields {
    year: i64,
    month: usize,
    day: i64,
    weekday: usize,
    hour: i64,
    minute: i64,
    second: i64,
    millisecond: i64,
}

impl Fields {
    fn new(ms: f64, offset: i32) -> Self {
        let local = ms.floor() as i64 + i64::from(offset) * 1000;
        let (days, rest) = (local.div_euclid(86_400_000), local.rem_euclid(86_400_000));
        let date = Date::of_day(days);
        Self {
            year: date.year,
            month: (date.month - 1) as usize,
            day: date.day,
            weekday: weekday_of_day(days) as usize,
            hour: rest / 3_600_000,
            minute: rest / 60_000 % 60,
            second: rest / 1000 % 60,
            millisecond: rest % 1000,
        }
    }
}

struct Writer<'a> {
    options: &'a DateOptions,
    fields: Fields,
    zone: &'a ZoneAt<'a>,
    ms: f64,
    value: String,
    out: Parts,
}

/// The type of the part that a field of a pattern writes.
fn part_kind(field: &str) -> &'static str {
    match field.as_bytes().first() {
        Some(b'G') => "era",
        Some(b'y') => "year",
        Some(b'M') => "month",
        Some(b'd') => "day",
        Some(b'E') => "weekday",
        Some(b'h' | b'H') => "hour",
        Some(b'm') => "minute",
        Some(b's') => "second",
        Some(b'S') => "fractionalSecond",
        Some(b'a' | b'B') => "dayPeriod",
        Some(b'z') => "timeZoneName",
        _ => "literal",
    }
}

impl Writer<'_> {
    /// The text of a name in the width of its field: the first letter, the first three or all.
    fn name(&mut self, name: &str, letters: usize) {
        let length = match letters {
            5 => 1,
            4 => name.len(),
            _ => 3,
        };
        self.value.push_str(&name[..length]);
    }

    fn number(&mut self, value: i64, letters: usize) {
        let _ = write!(self.value, "{value:0letters$}");
    }

    fn field(&mut self, field: &str, pattern: &str) {
        let letters = field.len();
        let fields = &self.fields;
        let era_year = if fields.year > 0 {
            fields.year
        } else {
            1 - fields.year
        };
        let hour = fields.hour;
        match field.as_bytes().first() {
            Some(b'G') => {
                let is_common = fields.year > 0;
                self.value.push_str(match letters {
                    4 if is_common => "Anno Domini",
                    4 => "Before Christ",
                    5 if is_common => "A",
                    5 => "B",
                    _ if is_common => "AD",
                    _ => "BC",
                });
            }
            Some(b'y') if letters == 2 => self.number(era_year % 100, 2),
            Some(b'y') => self.number(era_year, 1),
            Some(b'M') if letters <= 2 => self.number(fields.month as i64 + 1, letters),
            Some(b'M') => self.name(MONTHS[fields.month], letters),
            Some(b'd') => self.number(fields.day, letters),
            Some(b'E') => self.name(WEEKDAYS[fields.weekday], letters),
            Some(b'h' | b'H') => {
                let value = match self.options.hour_cycle {
                    HOUR_CYCLE_H11 => hour % 12,
                    HOUR_CYCLE_H23 => hour,
                    HOUR_CYCLE_H24 if hour == 0 => 24,
                    HOUR_CYCLE_H24 => hour,
                    _ => (hour + 11) % 12 + 1,
                };
                self.number(value, letters);
            }
            Some(b'm') => self.number(fields.minute, letters),
            Some(b's') => self.number(fields.second, letters),
            Some(b'S') => {
                let digits = usize::from(self.options.fraction_digits.clamp(1, 3));
                let value = fields.millisecond / [100, 10, 1][digits - 1];
                self.number(value, digits);
            }
            Some(b'a') => self.value.push_str(if hour < 12 { "AM" } else { "PM" }),
            Some(b'B') => {
                let is_noon = hour == 12
                    && (fields.minute == 0 || !pattern.contains("{m"))
                    && (fields.second == 0 || !pattern.contains("{s"));
                self.value.push_str(match hour {
                    12 if is_noon && self.options.day_period == 1 => "n",
                    12 if is_noon => "noon",
                    0..12 => "in the morning",
                    12..18 => "in the afternoon",
                    18..21 => "in the evening",
                    _ => "at night",
                });
            }
            Some(b'z') => {
                let kind = match letters {
                    1 if self.options.time_style != 0 => NAME_SHORT,
                    4 => NAME_LONG,
                    _ => self.options.zone_name,
                };
                self.value.push_str(&name_of(self.zone, kind, self.ms));
            }
            _ => {}
        }
    }

    fn pattern(&mut self, pattern: &str) {
        let mut rest = pattern;
        while let Some(start) = rest.find('{') {
            self.out.push("literal", &rest[..start]);
            let Some(length) = rest[start..].find('}') else {
                return;
            };
            let field = &rest[start + 1..start + length];
            self.value.clear();
            self.field(field, pattern);
            self.out.push(part_kind(field), &self.value);
            rest = &rest[start + length + 1..];
        }
        self.out.push("literal", rest);
    }
}

fn styled(options: &DateOptions) -> String {
    let date = match options.date_style {
        STYLE_FULL => "{EEEE}, {MMMM} {d}, {y}",
        STYLE_LONG => "{MMMM} {d}, {y}",
        STYLE_MEDIUM => "{MMM} {d}, {y}",
        STYLE_SHORT => "{M}/{d}/{yy}",
        _ => "",
    };
    let is_24 = matches!(options.hour_cycle, HOUR_CYCLE_H23 | HOUR_CYCLE_H24);
    let time = match (options.time_style, is_24) {
        (STYLE_FULL, false) => "{h}:{mm}:{ss} {a} {zzzz}",
        (STYLE_FULL, true) => "{HH}:{mm}:{ss} {zzzz}",
        (STYLE_LONG, false) => "{h}:{mm}:{ss} {a} {z}",
        (STYLE_LONG, true) => "{HH}:{mm}:{ss} {z}",
        (STYLE_MEDIUM, false) => "{h}:{mm}:{ss} {a}",
        (STYLE_MEDIUM, true) => "{HH}:{mm}:{ss}",
        (STYLE_SHORT, false) => "{h}:{mm} {a}",
        (STYLE_SHORT, true) => "{HH}:{mm}",
        _ => "",
    };
    let connector = match options.date_style {
        _ if date.is_empty() || time.is_empty() => "",
        STYLE_FULL | STYLE_LONG => " at ",
        _ => ", ",
    };
    format!("{date}{connector}{time}")
}

/// A time pattern with the name of the zone, as the stock Bun puts it next to what it shows in brackets: before a
/// fraction of a second, and in the place of a day period.
fn with_zone_name(time: &str) -> String {
    const FRACTION: &str = " ├F14: {S}┤";
    if let Some(before) = time.strip_suffix(FRACTION) {
        return format!("{before} {{z}}{FRACTION}");
    }
    let before = time.strip_suffix(" ├AM/PM: {B}┤").unwrap_or(time);
    format!("{before} {{z}}")
}

/// The pattern for the fields that are asked for.
fn composed(options: &DateOptions) -> String {
    let lines = tables::DATES.lines();
    let line = |index: usize| lines.get(index).copied().unwrap_or("");
    let index = |parts: &[(u8, usize)]| {
        parts
            .iter()
            .fold(0, |sum, &(value, count)| sum * count + usize::from(value).min(count - 1))
    };
    let date = line(index(&[
        (options.era, 4),
        (options.weekday, 4),
        (options.year, 3),
        (options.month, 6),
        (options.day, 3),
    ]));
    let is_24 = matches!(options.hour_cycle, HOUR_CYCLE_H23 | HOUR_CYCLE_H24);
    let time = line(
        DATE_PATTERNS
            + index(&[
                (u8::from(is_24), 2),
                (options.hour, 3),
                (options.minute, 3),
                (options.second, 3),
                (u8::from(options.day_period != 0), 2),
                (options.fraction_digits, 4),
            ]),
    );
    let time = match time {
        _ if options.zone_name == 0 => time.to_string(),
        "" => "{z}".to_string(),
        "{B}" => "{z} ├AM/PM: {B}┤".to_string(),
        time => with_zone_name(time),
    };
    if date.is_empty() {
        return time;
    }
    if time.is_empty() {
        return date.to_string();
    }
    let is_weekday_alone = options.weekday != 0
        && options.era == 0
        && options.year == 0
        && options.month == 0
        && options.day == 0;
    let connector = if is_weekday_alone && options.hour != 0 && options.zone_name == 0 {
        " "
    } else if options.month == 5 {
        " at "
    } else {
        ", "
    };
    format!("{date}{connector}{time}")
}

fn pattern_of(options: &DateOptions) -> String {
    if options.date_style != 0 || options.time_style != 0 {
        styled(options)
    } else {
        composed(options)
    }
}

/// `ms` is a time value of `Date`: finite, and within 8.64e15 of 1970.
pub fn format_date(options: &DateOptions, ms: f64, zone: &ZoneAt) -> String {
    date_parts(options, ms, zone).into_text()
}

/// What `format_date` writes, in its parts.
pub fn date_parts(options: &DateOptions, ms: f64, zone: &ZoneAt) -> Parts {
    let pattern = pattern_of(options);
    let mut writer = Writer {
        options,
        fields: Fields::new(ms, zone.offset),
        zone,
        ms,
        value: String::new(),
        out: Parts::default(),
    };
    writer.pattern(&pattern);
    writer.out
}

/// What `resolvedOptions` of a format with these options says: the widths are the ones of its pattern, so a minute
/// after an hour has two digits. `hour_cycle` is 0 for a format without an hour.
pub fn resolved(options: &DateOptions) -> DateOptions {
    let pattern = pattern_of(options);
    let is_styled = options.date_style != 0 || options.time_style != 0;
    let mut result = DateOptions {
        date_style: options.date_style,
        time_style: options.time_style,
        ..DateOptions::default()
    };
    for field in pattern.split('{').skip(1) {
        let Some(field) = field.split('}').next() else {
            continue;
        };
        let letters = field.len().min(5) as u8;
        let text = |letters: u8| match letters {
            5 => 1,
            4 => 3,
            _ => 2,
        };
        let number = letters.min(2);
        match field.as_bytes().first() {
            Some(b'G') => result.era = text(letters),
            Some(b'E') => result.weekday = text(letters),
            Some(b'y') => result.year = if letters == 2 { 2 } else { 1 },
            Some(b'M') => result.month = [1, 1, 2, 4, 5, 3][usize::from(letters)],
            Some(b'd') => result.day = number,
            Some(&hour @ (b'h' | b'H')) => {
                result.hour = number;
                result.hour_cycle = match options.hour_cycle {
                    0 if hour == b'h' => HOUR_CYCLE_H12,
                    0 => HOUR_CYCLE_H23,
                    cycle => cycle,
                };
            }
            Some(b'm') => result.minute = number,
            Some(b's') => result.second = number,
            Some(b'S') => result.fraction_digits = options.fraction_digits,
            Some(b'B') => result.day_period = options.day_period,
            Some(b'z') => result.zone_name = options.zone_name,
            _ => {}
        }
    }
    if is_styled {
        return DateOptions {
            hour_cycle: result.hour_cycle,
            date_style: options.date_style,
            time_style: options.time_style,
            ..DateOptions::default()
        };
    }
    result
}
