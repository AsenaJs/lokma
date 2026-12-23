//! The tables of `data/`: lines of text in zstd frames, opened at first use and never freed.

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
            Some(lines) => self.lines.get_or_init(|| lines),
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
}

impl Language {
    pub(crate) fn word(&self, key: &str) -> &'static str {
        self.words.value(key.as_bytes()).unwrap_or("")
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

/// `zone;name;name in summer;long name;long name in summer;short name;short name in summer`, and for some zones the
/// offset of summer time in seconds. An empty name stands for the offset.
pub(crate) static ZONES: Table = Table::new(include_bytes!("data/zones.zst"));
/// The identifiers that `Intl.supportedValuesOf("timeZone")` lists, one to a line.
pub(crate) static ZONE_LIST: Table = Table::new(include_bytes!("data/zone-list.zst"));
