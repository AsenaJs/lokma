//! `FormatDateTime` of ECMA-402, on the proleptic Gregorian calendar.
//!
//! A pattern is text with fields in braces: `{EEEE}, {MMMM} {d}, {y}`.

use crate::parts::Parts;
use crate::tables::{self, LANGUAGE_COUNT};
use crate::zone::{NAME_LONG, NAME_SHORT, NAME_SHORT_OFFSET, ZoneAt, name_of};
use bun_time_zone::{Date, weekday_of_day};
use std::fmt::Write as _;
use std::sync::OnceLock;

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
    /// 0 is the one of the language.
    pub hour_cycle: u8,
    pub date_style: u8,
    pub time_style: u8,
    /// A position in the languages of `tables.rs`.
    pub language: u8,
}

/// The words and patterns of a language. Narrow, short and long stand in this order, as `DateOptions` counts them.
struct Words {
    months: [[&'static str; 12]; 3],
    weekdays: [[&'static str; 7]; 3],
    /// Before year 1, and from it on.
    eras: [[&'static str; 2]; 3],
    /// Of each hour of the day.
    flexible: [[&'static str; 24]; 3],
    noon: [&'static str; 3],
    periods: [&'static str; 2],
    period_field: &'static str,
    hour_cycle: u8,
    /// Full, long, medium, short. A time with a 12-hour clock comes first.
    date_styles: [&'static str; 4],
    time_styles: [[&'static str; 4]; 2],
    /// With `{d}` for the date and `{t}` for the time.
    style_joins: [&'static str; 4],
    join_long: &'static str,
    join_other: &'static str,
    join_weekday: &'static str,
    /// What a numeric hour of 24 is next to the name of a zone: with seconds and without them, then the same next to an
    /// offset.
    zoned_hours: [&'static str; 4],
}

fn list<const N: usize>(text: &'static str) -> [&'static str; N] {
    let mut fields = text.split('|');
    [(); N].map(|()| fields.next().unwrap_or(""))
}

fn words(language: u8) -> &'static Words {
    static WORDS: [OnceLock<Words>; LANGUAGE_COUNT] = [const { OnceLock::new() }; LANGUAGE_COUNT];
    let index = usize::from(language).min(LANGUAGE_COUNT - 1);
    WORDS[index].get_or_init(|| {
        let table = tables::language(language);
        let word = |key: &str| table.word(&format!("date/{key}"));
        let widths = ["narrow", "short", "long"];
        let styles = [0, 1, 2, 3];
        Words {
            months: widths.map(|width| list(word(&format!("months/{width}")))),
            weekdays: widths.map(|width| list(word(&format!("weekdays/{width}")))),
            eras: widths.map(|width| list(word(&format!("eras/{width}")))),
            flexible: widths.map(|width| list(word(&format!("flexible/{width}")))),
            noon: widths.map(|width| word(&format!("noon/{width}"))),
            periods: list(word("periods")),
            period_field: word("periodField"),
            hour_cycle: match word("hourCycle") {
                "h23" => HOUR_CYCLE_H23,
                _ => HOUR_CYCLE_H12,
            },
            date_styles: styles.map(|style| word(&format!("style/{style}"))),
            time_styles: ["h12", "h23"]
                .map(|cycle| styles.map(|style| word(&format!("time/{cycle}/{style}")))),
            style_joins: styles.map(|style| word(&format!("styleJoin/{style}"))),
            join_long: word("join/long"),
            join_other: word("join/other"),
            join_weekday: word("join/weekday"),
            zoned_hours: list(word("zonedHours")),
        }
    })
}

/// The hour cycle of the options, or that of the language.
fn hour_cycle(options: &DateOptions) -> u8 {
    match options.hour_cycle {
        0 => words(options.language).hour_cycle,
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
        let words = words(self.options.language);
        match field.as_bytes().first() {
            Some(b'G') => {
                let era = words.eras[width_of(letters)][usize::from(fields.year > 0)];
                self.value.push_str(era);
            }
            Some(b'y') if letters == 2 => self.number(era_year % 100, 2),
            Some(b'y') => self.number(era_year, 1),
            Some(b'M') if letters <= 2 => self.number(fields.month as i64 + 1, letters),
            Some(b'M') => self
                .value
                .push_str(words.months[width_of(letters)][fields.month]),
            Some(b'd') => self.number(fields.day, letters),
            Some(b'E') => self
                .value
                .push_str(words.weekdays[width_of(letters)][fields.weekday]),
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
            Some(b'a') => self.value.push_str(words.periods[usize::from(hour >= 12)]),
            Some(b'B') => {
                let is_noon = hour == 12
                    && (fields.minute == 0 || !pattern.contains("{m"))
                    && (fields.second == 0 || !pattern.contains("{s"));
                let width = usize::from(self.options.day_period.clamp(1, 3) - 1);
                self.value.push_str(if is_noon {
                    words.noon[width]
                } else {
                    words.flexible[width][usize::try_from(hour).unwrap_or(0).min(23)]
                });
            }
            Some(b'z') => {
                let kind = match letters {
                    1 if self.options.time_style != 0 => NAME_SHORT,
                    4 => NAME_LONG,
                    _ => self.options.zone_name,
                };
                let name = name_of(self.options.language, self.zone, kind, self.ms);
                self.value.push_str(&name);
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

/// The text of the style `style`, one of `STYLE_*`, or none.
fn style_of(styles: &[&'static str; 4], style: u8) -> &'static str {
    match style {
        STYLE_FULL..=STYLE_SHORT => styles[usize::from(style - STYLE_FULL)],
        _ => "",
    }
}

/// `pattern` with the date and the time in their places.
fn joined(pattern: &str, date: &str, time: &str) -> String {
    pattern.replacen("{d}", date, 1).replacen("{t}", time, 1)
}

fn styled(options: &DateOptions) -> String {
    let words = words(options.language);
    let date = style_of(&words.date_styles, options.date_style);
    let time = style_of(&words.time_styles[usize::from(is_24(options))], options.time_style);
    if date.is_empty() || time.is_empty() {
        return format!("{date}{time}");
    }
    joined(style_of(&words.style_joins, options.date_style), date, time)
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

/// The pattern for the fields that are asked for.
fn composed(options: &DateOptions) -> String {
    let words = words(options.language);
    let lines = tables::language(options.language).dates.lines();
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
    let time = line(
        DATE_PATTERNS
            + index(&[
                (u8::from(is_24(options)), 2),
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
        "{B}" => format!("{{z}} ├{}: {{B}}┤", words.period_field),
        time if options.hour == 1 && is_24(options) && time.contains("{mm}") => {
            let is_offset = options.zone_name >= NAME_SHORT_OFFSET;
            let has_seconds = time.contains("{ss}") || time.contains("{S}");
            let hour = words.zoned_hours[usize::from(is_offset) * 2 + usize::from(!has_seconds)];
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
    let join = if is_weekday_alone && options.hour != 0 && options.zone_name == 0 {
        words.join_weekday
    } else if options.month == 5 {
        words.join_long
    } else {
        words.join_other
    };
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
        language: options.language,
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
            language: options.language,
            date_style: options.date_style,
            time_style: options.time_style,
            ..DateOptions::default()
        };
    }
    result
}
