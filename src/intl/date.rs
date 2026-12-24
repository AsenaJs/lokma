//! `FormatDateTime` of ECMA-402, on the proleptic Gregorian calendar.
//!
//! A pattern is text with fields in braces: `{EEEE}, {MMMM} {d}, {y}`.

use crate::parts::{Parts, Ranged, Source};
use crate::tables::{self, Key, key};
use crate::zone::{NAME_LONG, NAME_LONG_OFFSET, NAME_SHORT, NAME_SHORT_OFFSET, ZoneAt, name_of};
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
#[derive(Clone, Copy, Default, PartialEq, Eq)]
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
    /// 0 is the one of the language.
    pub hour_cycle: u8,
    pub date_style: u8,
    pub time_style: u8,
    /// Not 0 if `hour_cycle` comes from the option `hour12`, which leaves the cycle to the language.
    pub hour12: u8,
    /// The number of the locale in `src/icu/lokma/locale.rs`. This crate does not read it.
    pub locale: u32,
}

/// Narrow, short and long stand in this order, as `DateOptions` counts them.
const MONTHS: [Key; 3] = [key("date/months/narrow"), key("date/months/short"), key("date/months/long")];
const WEEKDAYS: [Key; 3] = [key("date/weekdays/narrow"), key("date/weekdays/short"), key("date/weekdays/long")];
const ERAS: [Key; 3] = [key("date/eras/narrow"), key("date/eras/short"), key("date/eras/long")];
const FLEXIBLE: [Key; 3] = [key("date/flexible/narrow"), key("date/flexible/short"), key("date/flexible/long")];
const NOONS: [Key; 3] = [key("date/noon/narrow"), key("date/noon/short"), key("date/noon/long")];
/// Full, long, medium, short, and for a time the 12-hour clock first.
const DATE_STYLES: [Key; 4] = [key("date/style/0"), key("date/style/1"), key("date/style/2"), key("date/style/3")];
/// What a date style and what joins it to the times are before two times in one day that are written whole. In Turkish
/// the short style has a month without a leading zero there.
const DATE_STYLE_PREFIXES: [Key; 4] = [
    key("date/range/style/0"),
    key("date/range/style/1"),
    key("date/range/style/2"),
    key("date/range/style/3"),
];
const TIME_STYLES: [[Key; 4]; 2] = [
    [key("date/time/h12/0"), key("date/time/h12/1"), key("date/time/h12/2"), key("date/time/h12/3")],
    [key("date/time/h23/0"), key("date/time/h23/1"), key("date/time/h23/2"), key("date/time/h23/3")],
];
const STYLE_JOINS: [Key; 4] = [
    key("date/styleJoin/0"),
    key("date/styleJoin/1"),
    key("date/styleJoin/2"),
    key("date/styleJoin/3"),
];

fn word(key: Key) -> &'static str {
    tables::ENGLISH.word(key)
}

/// The word at `index` of a list whose words have `|` between them.
fn item(key: Key, index: usize) -> &'static str {
    word(key).split('|').nth(index).unwrap_or("")
}

/// The hour cycle of the options, or that of the language.
fn hour_cycle(options: &DateOptions) -> u8 {
    match options.hour_cycle {
        0 if word(const { key("date/hourCycle") }) == "h23" => HOUR_CYCLE_H23,
        0 => HOUR_CYCLE_H12,
        cycle => cycle,
    }
}

fn is_24(options: &DateOptions) -> bool {
    matches!(hour_cycle(options), HOUR_CYCLE_H23 | HOUR_CYCLE_H24)
}

/// The place of a width among narrow, short and long, for the number of letters of a field.
fn width_of(letters: usize) -> usize {
    match letters {
        5 => 0,
        4 => 2,
        _ => 1,
    }
}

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
    out: &'a mut Parts,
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
        Some(b'z' | b'Z' | b'O') => "timeZoneName",
        _ => "literal",
    }
}

impl Writer<'_> {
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
                let era = item(ERAS[width_of(letters)], usize::from(fields.year > 0));
                self.value.push_str(era);
            }
            Some(b'y') if letters == 2 => self.number(era_year % 100, 2),
            Some(b'y') => self.number(era_year, 1),
            Some(b'M') if letters <= 2 => self.number(fields.month as i64 + 1, letters),
            Some(b'M') => self
                .value
                .push_str(item(MONTHS[width_of(letters)], fields.month)),
            Some(b'd') => self.number(fields.day, letters),
            Some(b'E') => self
                .value
                .push_str(item(WEEKDAYS[width_of(letters)], fields.weekday)),
            Some(b'h' | b'H') => {
                let value = match hour_cycle(self.options) {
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
            Some(b'a') => self
                .value
                .push_str(item(const { key("date/periods") }, usize::from(hour >= 12))),
            Some(b'B') => {
                let is_noon = hour == 12
                    && (fields.minute == 0 || !pattern.contains("{m"))
                    && (fields.second == 0 || !pattern.contains("{s"));
                let width = usize::from(self.options.day_period.clamp(1, 3) - 1);
                self.value.push_str(if is_noon {
                    word(NOONS[width])
                } else {
                    item(FLEXIBLE[width], usize::try_from(hour).unwrap_or(0))
                });
            }
            Some(b'z') => {
                let kind = match letters {
                    1 if self.options.time_style != 0 => NAME_SHORT,
                    4 => NAME_LONG,
                    _ => self.options.zone_name,
                };
                self.zone_name(kind);
            }
            Some(b'Z') => self.zone_name(if letters == 4 { NAME_LONG } else { NAME_SHORT }),
            Some(b'O') => self.zone_name(if letters == 4 { NAME_LONG_OFFSET } else { NAME_SHORT_OFFSET }),
            _ => {}
        }
    }

    fn zone_name(&mut self, kind: u8) {
        let name = name_of(self.zone, kind, self.ms);
        self.value.push_str(&name);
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

/// The text of the style `style`, one of `STYLE_*`, or none.
fn style_of(keys: &[Key; 4], style: u8) -> &'static str {
    match style {
        STYLE_FULL..=STYLE_SHORT => word(keys[usize::from(style - STYLE_FULL)]),
        _ => "",
    }
}

/// `pattern` with the date and the time in their places.
fn joined(pattern: &str, date: &str, time: &str) -> String {
    pattern.replacen("{d}", date, 1).replacen("{t}", time, 1)
}

fn styled(options: &DateOptions) -> String {
    let date = style_of(&DATE_STYLES, options.date_style);
    let time = style_of(&TIME_STYLES[usize::from(is_24(options))], options.time_style);
    if date.is_empty() || time.is_empty() {
        return format!("{date}{time}");
    }
    joined(style_of(&STYLE_JOINS, options.date_style), date, time)
}

/// A time pattern with the name of the zone, as the stock Bun puts it next to what it shows in brackets: before seconds
/// and fractions of them, and in the place of a day period.
fn with_zone_name(time: &str) -> String {
    if let Some(at) = time.rfind(" ├") {
        let (before, bracket) = time.split_at(at);
        if bracket.ends_with("{S}┤") {
            return format!("{before} {{z}}{bracket}");
        }
        if bracket.ends_with("{B}┤") {
            return format!("{before} {{z}}");
        }
    }
    if let Some(at) = time.rfind(" (").filter(|_| time.ends_with("{s})")) {
        let (before, bracket) = time.split_at(at);
        return format!("{before} {{z}}{bracket}");
    }
    format!("{time} {{z}}")
}

/// The place of a set of fields among all of them, each with the number of its values.
fn place_of(fields: &[(u8, usize)]) -> usize {
    fields
        .iter()
        .fold(0, |sum, &(value, count)| sum * count + usize::from(value).min(count - 1))
}

fn date_index(options: &DateOptions) -> usize {
    place_of(&[
        (options.era, 4),
        (options.weekday, 4),
        (options.year, 3),
        (options.month, 6),
        (options.day, 3),
    ])
}

fn time_index(options: &DateOptions) -> usize {
    place_of(&[
        (u8::from(is_24(options)), 2),
        (options.hour, 3),
        (options.minute, 3),
        (options.second, 3),
        (u8::from(options.day_period != 0), 2),
        (options.fraction_digits, 4),
    ])
}

/// An `era` that leaves the width to the pattern. Only `src/icu` gets it: no style of English has an era.
pub const ERA_OF_PATTERN: u8 = 4;

/// `toLocaleString` of a `Temporal.Instant` whose options have an hour cycle and no time: the pattern is that of the
/// language, and the hour has as many digits as the cycle asks for.
pub const HOUR12_OVER_LOCALE: u8 = 2;

/// The pattern for the fields that are asked for.
fn composed(options: &DateOptions) -> String {
    if options.hour12 == HOUR12_OVER_LOCALE && options.hour != 0 {
        let normal = composed(&DateOptions { hour12: 1, ..*options });
        let pattern = composed(&DateOptions { hour_cycle: 0, hour12: 0, ..*options });
        if normal.contains("{HH}") || normal.contains("{hh}") {
            return pattern.replacen("{h}", "{hh}", 1).replacen("{H}", "{HH}", 1);
        }
        return pattern;
    }
    let lines = tables::ENGLISH.dates.lines();
    let line = |index: usize| lines.get(index).copied().unwrap_or("");
    let date = line(date_index(options));
    let time = line(DATE_PATTERNS + time_index(options));
    let time = match time {
        _ if options.zone_name == 0 => time.to_string(),
        "" => "{z}".to_string(),
        "{B}" => format!("{{z}} ├{}: {{B}}┤", word(const { key("date/periodField") })),
        time if options.hour == 1 && is_24(options) && time.contains("{mm}") => {
            let index = usize::from(options.zone_name.clamp(1, 4) - 1) * 6
                + usize::from(options.minute == 2) * 3
                + usize::from(options.second.min(2));
            let hour = item(const { key("date/zonedHours") }, index);
            with_zone_name(&time.replacen("{HH}", "{H}", 1).replacen("{H}", hour, 1))
        }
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
    let key = if is_weekday_alone && options.hour != 0 && options.zone_name == 0 {
        const { key("date/join/weekday") }
    } else if options.month == 5 {
        const { key("date/join/long") }
    } else {
        const { key("date/join/other") }
    };
    let join = word(key);
    joined(join, date, &time)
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
    let mut out = Parts::default();
    write_pattern(&mut out, options, (ms, zone), &pattern_of(options));
    out
}

/// An instant with what its zone is then.
type Instant<'a> = (f64, &'a ZoneAt<'a>);

fn write_pattern(out: &mut Parts, options: &DateOptions, (ms, zone): Instant, pattern: &str) {
    if pattern.is_empty() {
        return;
    }
    let mut writer = Writer {
        options,
        fields: Fields::new(ms, zone.offset),
        zone,
        ms,
        value: String::new(),
        out,
    };
    writer.pattern(pattern);
}

/// The lines of the ranges table: those of the sets of date fields, those of the sets of time fields with each kind of
/// zone name, those of the date styles and those of the time styles.
const RANGE_TIMES: usize = DATE_PATTERNS * DATE_RANGES;
const RANGE_DATE_STYLES: usize = RANGE_TIMES + 432 * ZONE_NAMES * TIME_RANGES;
const RANGE_TIME_STYLES: usize = RANGE_DATE_STYLES + 4 * DATE_RANGES;
/// The greatest field that differs: era, year, month, day. And for one day: half of the day, hour, minute, second,
/// fraction of a second.
const DATE_RANGES: usize = 4;
const TIME_RANGES: usize = 5;
/// No zone name, and the four kinds.
const ZONE_NAMES: usize = 5;

/// The line of the ranges table at `index`. The first line has two characters for each index, which count from `0` in
/// base 64 the lines after it.
fn range_line(index: usize) -> &'static str {
    let lines = tables::ENGLISH.ranges.lines();
    let digit = |at: usize| {
        lines
            .first()
            .and_then(|places| places.as_bytes().get(at))
            .map_or(0, |&digit| usize::from(digit.saturating_sub(b'0')))
    };
    let place = digit(2 * index) * 64 + digit(2 * index + 1);
    lines.get(place + 1).copied().unwrap_or("")
}

fn date_difference(a: &Fields, b: &Fields) -> Option<usize> {
    [
        (a.year > 0) != (b.year > 0),
        a.year != b.year,
        a.month != b.month,
        a.day != b.day,
    ]
    .iter()
    .position(|&differs| differs)
}

fn time_difference(a: &Fields, b: &Fields) -> Option<usize> {
    [
        (a.hour >= 12) != (b.hour >= 12),
        a.hour != b.hour,
        a.minute != b.minute,
        a.second != b.second,
        a.millisecond != b.millisecond,
    ]
    .iter()
    .position(|&differs| differs)
}

/// The options without what is of a time.
fn date_only(options: &DateOptions) -> DateOptions {
    DateOptions {
        hour: 0,
        minute: 0,
        second: 0,
        day_period: 0,
        fraction_digits: 0,
        zone_name: 0,
        time_style: 0,
        ..*options
    }
}

/// The options without what is of a date.
fn time_only(options: &DateOptions) -> DateOptions {
    DateOptions {
        era: 0,
        weekday: 0,
        year: 0,
        month: 0,
        day: 0,
        date_style: 0,
        ..*options
    }
}

/// The two instants, each as it is written alone, with the separator between them.
fn two_dates(options: &DateOptions, a: Instant, b: Instant) -> Ranged {
    let mut range = Ranged::default();
    add_two(&mut range, options, a, b);
    range
}

fn add_two(range: &mut Ranged, options: &DateOptions, a: Instant, b: Instant) {
    add_two_of(range, options, &pattern_of(options), a, b);
}

fn add_two_of(range: &mut Ranged, options: &DateOptions, pattern: &str, a: Instant, b: Instant) {
    range.add_between_literals(Source::Start, |out| write_pattern(out, options, a, pattern));
    range.add(Source::Shared, |out| out.push("literal", word(const { key("date/range/separator") })));
    range.add_between_literals(Source::End, |out| write_pattern(out, options, b, pattern));
}

/// The two instants, each in `pattern`, with the separator between them.
fn two_of(options: &DateOptions, pattern: &str, a: Instant, b: Instant) -> Ranged {
    let mut range = Ranged::default();
    add_two_of(&mut range, options, pattern, a, b);
    range
}

fn one_date(options: &DateOptions, a: Instant) -> Ranged {
    let mut range = Ranged::default();
    range.add(Source::Shared, |out| write_pattern(out, options, a, &pattern_of(options)));
    range
}

/// What a line of the ranges table says: the pattern before both instants, of the first, between them, of the second and
/// after both.
fn add_segments(range: &mut Ranged, options: &DateOptions, a: Instant, b: Instant, line: &str) {
    let mut segments = line.split('\t');
    for (source, instant) in [
        (Source::Shared, a),
        (Source::Start, a),
        (Source::Shared, a),
        (Source::End, b),
        (Source::Shared, b),
    ] {
        let segment = segments.next().unwrap_or("");
        range.add(source, |out| write_pattern(out, options, instant, segment));
    }
}

/// The options that both instants of two different days are written with, where each of them has a time and is written
/// whole. What has no date gets one. Where a date does not have the greatest field that differs, it gets that one and
/// the finer ones, and where only the month differs and there is no year, it gets the day. A 12-hour clock has no
/// leading zero there. Nothing is added to a date next to a time that has no hour, or that has seconds or a fraction.
fn with_dates(options: &DateOptions, has_date: bool, difference: usize) -> DateOptions {
    let mut result = *options;
    if options.date_style != 0 {
        return result;
    }
    if !is_24(options) {
        result.hour = result.hour.min(1);
    }
    if !has_date {
        (result.year, result.month, result.day) = (1, 1, 1);
        if difference == 0 {
            result.era = 2;
        }
        return result;
    }
    if options.hour == 0 || options.second != 0 || options.fraction_digits != 0 {
        return result;
    }
    let is_missing = [result.era, result.year, result.month, result.day][difference] == 0;
    if is_missing {
        result.day = result.day.max(1);
        if difference <= 2 {
            result.month = result.month.max(1);
        }
        if difference <= 1 {
            result.year = result.year.max(1);
        }
        if difference == 0 {
            result.era = 2;
        }
    } else if difference == 2 && result.year == 0 {
        result.day = result.day.max(1);
    }
    result
}

/// The pattern of a date style with the era, which the style itself does not show.
fn style_with_era(options: &DateOptions) -> String {
    let style = style_of(&DATE_STYLES, options.date_style);
    let mut date = fields_of(options, style);
    date.era = 2;
    composed(&date)
}

/// `PartitionDateTimeRangePattern`.
pub fn date_range(options: &DateOptions, start: (f64, &ZoneAt), end: (f64, &ZoneAt)) -> Ranged {
    let (a, b) = (Fields::new(start.0, start.1.offset), Fields::new(end.0, end.1.offset));
    let pattern = pattern_of(options);
    let has = |fields: &[u8]| {
        pattern
            .split('{')
            .skip(1)
            .any(|field| field.bytes().next().is_some_and(|first| fields.contains(&first)))
    };
    let has_date = has(b"GyMdE");
    let has_time = has(b"hHmsSaB");
    if let Some(difference) = date_difference(&a, &b) {
        let alone = options;
        let mut shown = *options;
        if !(has_date && has_time) && matches!(shown.zone_name, NAME_SHORT_OFFSET | NAME_LONG_OFFSET) {
            shown.zone_name = 0;
        }
        let options = &shown;
        if has_time {
            if options.date_style != 0 && options.time_style == STYLE_SHORT && difference == 0 {
                let pattern = joined(
                    style_of(&STYLE_JOINS, options.date_style),
                    &style_with_era(options),
                    style_of(&TIME_STYLES[usize::from(is_24(options))], options.time_style),
                );
                return two_of(options, &pattern, start, end);
            }
            let options = with_dates(options, has_date, difference);
            if has_date || options.time_style == 0 {
                return two_dates(&options, start, end);
            }
            let date = DateOptions {
                year: 1,
                month: 1,
                day: 1,
                era: if difference == 0 { 2 } else { 0 },
                ..DateOptions::default()
            };
            let pattern = joined(
                word(const { key("date/join/other") }),
                &composed(&date),
                &pattern_of(&options),
            );
            return two_of(&options, &pattern, start, end);
        }
        if alone.zone_name != 0 {
            let finest = match () {
                () if has(b"dE") => 3,
                () if has(b"M") => 2,
                () if has(b"y") => 1,
                () => 0,
            };
            if difference > finest {
                return one_date(alone, start);
            }
            let is_offset = matches!(alone.zone_name, NAME_SHORT_OFFSET | NAME_LONG_OFFSET);
            let is_left_out = if has(b"y") {
                (has(b"M") && has(b"d")) || !has(b"dE")
            } else {
                !has(b"G") && has(b"d") && (!has(b"E") || has(b"M")) && !(has(b"M") && difference == 0)
            };
            if !(is_offset && is_left_out) {
                return two_dates(alone, start, end);
            }
        }
        let line = if options.date_style != 0 {
            let style = usize::from(options.date_style.clamp(STYLE_FULL, STYLE_SHORT) - STYLE_FULL);
            range_line(RANGE_DATE_STYLES + style * DATE_RANGES + difference)
        } else {
            range_line(date_index(options) * DATE_RANGES + difference)
        };
        return match line {
            "" => one_date(options, start),
            "f" => two_dates(options, start, end),
            line => {
                let mut range = Ranged::default();
                add_segments(&mut range, options, start, end, line);
                range
            }
        };
    }
    let Some(difference) = time_difference(&a, &b).filter(|_| has_time) else {
        return one_date(options, start);
    };
    let alone = options;
    let mut shown = *options;
    if has_date && shown.time_style == STYLE_FULL {
        shown.time_style = STYLE_LONG;
    }
    let options = &shown;
    let line = if options.time_style != 0 {
        let style = usize::from(options.time_style.clamp(STYLE_FULL, STYLE_SHORT) - STYLE_FULL);
        let cycle = usize::from(is_24(options));
        range_line(
            RANGE_TIME_STYLES + (style * 2 + cycle) * TIME_RANGES + difference,
        )
    } else {
        let zone = usize::from(options.zone_name).min(ZONE_NAMES - 1);
        range_line(
            RANGE_TIMES + (time_index(options) * ZONE_NAMES + zone) * TIME_RANGES + difference,
        )
    };
    if line.is_empty() {
        return one_date(alone, start);
    }
    let mut range = Ranged::default();
    if has_date {
        let date = date_only(options);
        let prefix = if date.date_style != 0 && line == "f" {
            style_of(&DATE_STYLE_PREFIXES, date.date_style).to_string()
        } else {
            [
                &*pattern_of(&date),
                word(const { key("date/range/join") }),
            ]
            .concat()
        };
        range.add(Source::Shared, |out| write_pattern(out, &date, start, &prefix));
    }
    let mut time = time_only(options);
    if line == "f" {
        if has_date {
            time.zone_name = match time.zone_name {
                NAME_LONG => NAME_SHORT,
                NAME_SHORT_OFFSET | NAME_LONG_OFFSET => 0,
                name => name,
            };
        }
        add_two(&mut range, &time, start, end);
    } else {
        add_segments(&mut range, &time, start, end, line);
    }
    range
}

/// What `resolvedOptions` of a format with these options says: the widths are the ones of its pattern, so a minute
/// after an hour has two digits. `hour_cycle` is 0 for a format without an hour.
pub fn resolved(options: &DateOptions) -> DateOptions {
    let pattern = pattern_of(options);
    let is_styled = options.date_style != 0 || options.time_style != 0;
    let result = fields_of(options, &pattern);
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

/// The fields that the pattern of the options shows, also the ones of a style.
pub fn shown_fields(options: &DateOptions) -> DateOptions {
    fields_of(options, &pattern_of(options))
}

/// The fields that `pattern` shows, with their widths.
fn fields_of(options: &DateOptions, pattern: &str) -> DateOptions {
    let mut result = DateOptions {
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
    result
}
