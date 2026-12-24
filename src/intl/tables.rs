//! The tables of `data/`: lines of text, all but `zones.txt` in zstd frames, opened at first use and never freed.

use bun_zstd_decoder::{ContentSize, Output, decompress, frame_content_size};
use std::cmp::Ordering;
use std::sync::OnceLock;

pub(crate) struct Table {
    frame: &'static [u8],
    lines: OnceLock<Vec<&'static str>>,
}

impl Table {
    const fn new(frame: &'static [u8]) -> Self {
        Self {
            frame,
            lines: OnceLock::new(),
        }
    }

    /// Empty only for a frame that is not sound, which the built-in ones are.
    pub(crate) fn lines(&self) -> &[&'static str] {
        if let Some(lines) = self.lines.get() {
            return lines;
        }
        match open(self.frame) {
            Some(lines) => keep(&self.lines, lines),
            None => &[],
        }
    }

    /// What follows the tab of the line that starts with `key`, in a table of `key`, a tab and a value, ordered by key.
    /// No key has a character below the tab, so the order of the lines is that of their keys.
    pub(crate) fn value(&self, key: &[u8]) -> Option<&'static str> {
        let lines = self.lines();
        let order = |line: &&str| {
            let line = line.as_bytes();
            let rest = match line.get(key.len()) {
                None | Some(b'\t') => Ordering::Equal,
                Some(_) => Ordering::Greater,
            };
            line[..key.len().min(line.len())].cmp(key).then(rest)
        };
        let index = lines.binary_search_by(order).ok()?;
        Some(lines[index].get(key.len() + 1..).unwrap_or(""))
    }
}

/// Puts `lines` into a cell that nothing has filled yet. The cells of this module share it, so its code is there once.
fn keep<'a>(cell: &'a OnceLock<Vec<&'static str>>, lines: Vec<&'static str>) -> &'a [&'static str] {
    cell.get_or_init(|| lines)
}

fn open(frame: &[u8]) -> Option<Vec<&'static str>> {
    let ContentSize::Known(size) = frame_content_size(frame) else {
        return None;
    };
    let size = usize::try_from(size).ok()?;
    let mut text = vec![0u8; size];
    decompress(frame, &mut Output::slice(&mut text), None).ok()?;
    let text: &'static str = std::str::from_utf8(text.leak()).ok()?;
    Some(text.lines().collect())
}

/// The words that `date.rs` and `number.rs` ask for. Each language finds them in its table once.
pub(crate) const KEYS: [&str; 69] = [
    "date/eras/long",
    "date/eras/narrow",
    "date/eras/short",
    "date/flexible/long",
    "date/flexible/narrow",
    "date/flexible/short",
    "date/hourCycle",
    "date/join/long",
    "date/join/other",
    "date/join/weekday",
    "date/months/long",
    "date/months/narrow",
    "date/months/short",
    "date/noon/long",
    "date/noon/narrow",
    "date/noon/short",
    "date/periodField",
    "date/periods",
    "date/range/join",
    "date/range/separator",
    "date/range/style/0",
    "date/range/style/1",
    "date/range/style/2",
    "date/range/style/3",
    "date/style/0",
    "date/style/1",
    "date/style/2",
    "date/style/3",
    "date/styleJoin/0",
    "date/styleJoin/1",
    "date/styleJoin/2",
    "date/styleJoin/3",
    "date/time/h12/0",
    "date/time/h12/1",
    "date/time/h12/2",
    "date/time/h12/3",
    "date/time/h23/0",
    "date/time/h23/1",
    "date/time/h23/2",
    "date/time/h23/3",
    "date/weekdays/long",
    "date/weekdays/narrow",
    "date/weekdays/short",
    "date/zonedHours",
    "number/accounting",
    "number/approximately",
    "number/compact/long/0",
    "number/compact/long/1",
    "number/compact/long/2",
    "number/compact/long/3",
    "number/compact/short/0",
    "number/compact/short/1",
    "number/compact/short/2",
    "number/compact/short/3",
    "number/compactPercent",
    "number/currency",
    "number/currencyName",
    "number/decimal",
    "number/exponent",
    "number/group",
    "number/infinity",
    "number/minus",
    "number/nan",
    "number/percent",
    "number/percentSign",
    "number/plus",
    "number/pluralZeros",
    "number/range",
    "number/rangeCategory",
];

/// The place of a word in `KEYS`.
#[derive(Clone, Copy)]
pub(crate) struct Key(u8);

/// Panics for a name that `KEYS` does not have, so in a constant a mistyped one does not compile.
pub(crate) const fn key(name: &str) -> Key {
    let mut index = 0;
    while index < KEYS.len() {
        let (one, other) = (KEYS[index].as_bytes(), name.as_bytes());
        if one.len() == other.len() {
            let mut at = 0;
            while at < one.len() && one[at] == other[at] {
                at += 1;
            }
            if at == one.len() {
                return Key(index as u8);
            }
        }
        index += 1;
    }
    panic!("no such key")
}

/// What a language has of its own.
pub(crate) struct Language {
    /// 864 patterns of date fields, then 432 of time fields. `date.rs` has the order.
    pub(crate) dates: Table,
    /// `code;digits;symbol;narrow symbol;name of one;name of others`, ordered by code. An empty field has the value
    /// before it, the code for the symbol, and 2 for the digits. A seventh field `plain` says that the accounting form of
    /// the currency is the usual one, although that of the language is another.
    pub(crate) currencies: Table,
    /// `type;code`, a tab and the name, as `Intl.DisplayNames` says it, ordered by what is before the tab.
    pub(crate) names: Table,
    /// A key, a tab and a text: the symbols and patterns of numbers, the words and patterns of dates, relative times,
    /// lists, durations, the rules of plurals and the letters that the language orders on its own.
    pub(crate) words: Table,
    /// `long name;long name in summer;short name;short name in summer` of the zone in the same line of `ZONES`. None for
    /// English, whose names `ZONES` has itself.
    pub(crate) zone_names: Option<Table>,
    /// How `formatRange` writes the dates and times of `date.rs`, which has the order.
    pub(crate) ranges: Table,
    /// The words of `KEYS`, in their order.
    known: OnceLock<Vec<&'static str>>,
}

impl Language {
    #[inline(never)]
    pub(crate) fn word(&self, key: Key) -> &'static str {
        let known = match self.known.get() {
            Some(known) => known,
            None => keep(
                &self.known,
                KEYS.iter()
                    .map(|name| self.words.value(name.as_bytes()).unwrap_or(""))
                    .collect(),
            ),
        };
        known[usize::from(key.0)]
    }
}

macro_rules! language {
    ($code:literal, $zone_names:expr) => {
        Language {
            dates: Table::new(include_bytes!(concat!("data/", $code, "-dates.zst"))),
            currencies: Table::new(include_bytes!(concat!("data/", $code, "-currencies.zst"))),
            names: Table::new(include_bytes!(concat!("data/", $code, "-names.zst"))),
            words: Table::new(include_bytes!(concat!("data/", $code, "-words.zst"))),
            zone_names: $zone_names,
            ranges: Table::new(include_bytes!(concat!("data/", $code, "-ranges.zst"))),
            known: OnceLock::new(),
        }
    };
}

pub(crate) const LANGUAGE_COUNT: usize = 2;

/// English first, which stands in for a language that is not there. `intl_options_languages` of `intl_options.h` has the
/// same order.
pub(crate) static LANGUAGES: [Language; LANGUAGE_COUNT] = [
    language!("en", None),
    language!("tr", Some(Table::new(include_bytes!("data/tr-zones.zst")))),
];

pub(crate) fn language(index: u8) -> &'static Language {
    LANGUAGES.get(usize::from(index)).unwrap_or(&LANGUAGES[0])
}

/// The names, `name;name in summer;long name;long name in summer;short name;short name in summer`, and for some zones the
/// offset of summer time in seconds, and `zone;line of its names`, ordered by zone. An empty name stands for the offset, `=`
/// for the name two columns before it. Not packed: any program can print a date, and few of these need the reader of zstd.
pub(crate) fn zones() -> (&'static [&'static str], &'static [&'static str]) {
    static LINES: OnceLock<Vec<&'static str>> = OnceLock::new();
    let lines = match LINES.get() {
        Some(lines) => lines,
        None => keep(&LINES, include_str!("data/zones.txt").lines().collect()),
    };
    let middle = lines
        .iter()
        .position(|line| line.is_empty())
        .unwrap_or(lines.len());
    let (names, zones) = lines.split_at(middle);
    (names, zones.get(1..).unwrap_or(&[]))
}
/// The identifiers that `Intl.supportedValuesOf("timeZone")` lists, one to a line.
pub(crate) static ZONE_LIST: Table = Table::new(include_bytes!("data/zone-list.zst"));
