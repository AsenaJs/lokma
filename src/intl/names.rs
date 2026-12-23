//! The names of languages, regions, scripts, currencies, calendars and date fields in English.

use crate::tables;

/// The name under `type;code`, or `style/type;code`.
pub fn display_name(key: &[u8]) -> Option<&'static str> {
    let lines = tables::NAMES.lines();
    let split = |line: &'static str| {
        let end = line.bytes().position(|byte| byte == b'\t').unwrap_or(line.len());
        (&line.as_bytes()[..end], line.get(end + 1..).unwrap_or(""))
    };
    lines
        .binary_search_by(|line| split(line).0.cmp(key))
        .ok()
        .map(|index| split(lines[index]).1)
}
