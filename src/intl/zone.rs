//! What a time zone is called.

use crate::tables;

/// A zone at one instant. `name` is its identifier, in any case of letters. It is empty for a zone without one.
#[derive(Clone, Copy)]
pub struct ZoneAt<'a> {
    pub name: &'a [u8],
    /// Seconds east of UTC.
    pub offset: i32,
    pub is_summer: bool,
}

/// The values of `timeZoneName` that are built.
pub const NAME_SHORT: u8 = 1;
pub const NAME_LONG: u8 = 2;
pub const NAME_SHORT_OFFSET: u8 = 3;
pub const NAME_LONG_OFFSET: u8 = 4;

/// The columns of the names, each with its summer time after it.
const DATE_STRING: usize = 0;
const LONG: usize = 2;
const SHORT: usize = 4;
const SUMMER_OFFSET: usize = 6;

/// A zone of the table: its place, its identifier and its names.
struct Row {
    index: usize,
    zone: &'static str,
    names: &'static str,
}

fn row(name: &[u8]) -> Option<Row> {
    let (names, zones) = tables::zones();
    let lower = |text: &[u8]| text.iter().map(u8::to_ascii_lowercase).collect::<Vec<u8>>();
    let wanted = lower(name);
    let index = zones
        .binary_search_by(|line| {
            let end = line.find(';').unwrap_or(line.len());
            line.as_bytes()[..end]
                .iter()
                .map(u8::to_ascii_lowercase)
                .cmp(wanted.iter().copied())
        })
        .ok()?;
    let (zone, line) = zones[index].split_once(';')?;
    let names = names.get(line.parse::<usize>().ok()?)?;
    Some(Row { index, zone, names })
}

/// The identifiers of `Intl.supportedValuesOf("timeZone")`.
pub fn supported_names() -> &'static [&'static str] {
    tables::ZONE_LIST.lines()
}

/// The identifier with its letters in the case that the list of zones has them in.
pub fn canonical_name(name: &[u8]) -> Option<&'static str> {
    row(name).map(|row| row.zone)
}

/// Whether the zone has its summer time. A line with an offset at its end says it by the offset, not by the flag of the
/// zone file.
fn is_summer(names: &str, zone: &ZoneAt) -> bool {
    match names.split(';').nth(SUMMER_OFFSET).map(str::parse::<i32>) {
        Some(Ok(offset)) => zone.offset == offset,
        _ => zone.is_summer,
    }
}

/// The column of the zone for summer time or not.
fn field(names: &'static str, column: usize, zone: &ZoneAt) -> &'static str {
    let column = column + usize::from(is_summer(names, zone));
    let name = |column| names.split(';').nth(column).unwrap_or("");
    match name(column) {
        "=" => name(column - 2),
        name => name,
    }
}

/// `GMT+3` or, with `is_long`, `GMT+03:00`. Seconds only if there are any.
fn offset_text(offset: i32, is_long: bool) -> String {
    let sign = if offset < 0 { '-' } else { '+' };
    let all = offset.unsigned_abs();
    let (hours, minutes, seconds) = (all / 3600, all / 60 % 60, all % 60);
    let mut text = if is_long {
        format!("GMT{sign}{hours:02}:{minutes:02}")
    } else if minutes != 0 || seconds != 0 {
        format!("GMT{sign}{hours}:{minutes:02}")
    } else {
        format!("GMT{sign}{hours}")
    };
    if seconds != 0 {
        text.push_str(&format!(":{seconds:02}"));
    }
    text
}

/// The `timeZoneName` of a time, `ms` since 1970. The names are the ones of today: before 1970 only UTC has one.
pub(crate) fn name_of(language: u8, zone: &ZoneAt, kind: u8, ms: f64) -> String {
    let is_long = matches!(kind, NAME_LONG | NAME_LONG_OFFSET);
    if matches!(kind, NAME_SHORT | NAME_LONG)
        && let Some(row) = row(zone.name)
    {
        let has_no_history = row.names.split(';').nth(SHORT) == Some("UTC");
        let column = if is_long { LONG } else { SHORT };
        let name = match &tables::language(language).zone_names {
            None => field(row.names, column, zone),
            Some(names) => names
                .lines()
                .get(row.index)
                .and_then(|line| {
                    line.split(';')
                        .nth(column - LONG + usize::from(is_summer(row.names, zone)))
                })
                .unwrap_or(""),
        };
        if !name.is_empty() && (ms >= 0.0 || has_no_history) {
            return name.to_string();
        }
    }
    offset_text(zone.offset, is_long)
}

/// What `Date.prototype.toString` puts between the parentheses.
pub fn date_string_zone_name(zone: &ZoneAt) -> std::borrow::Cow<'static, str> {
    let name = row(zone.name).map_or("", |row| field(row.names, DATE_STRING, zone));
    if name.is_empty() {
        offset_text(zone.offset - zone.offset % 60, true).into()
    } else {
        name.into()
    }
}
