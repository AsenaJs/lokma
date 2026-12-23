//! The tables of `data/`: lines of text in zstd frames, opened at first use and never freed.

use bun_zstd_decoder::{ContentSize, Output, decompress, frame_content_size};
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

/// 864 patterns of date fields, then 432 of time fields. `date.rs` has the order.
pub(crate) static DATES: Table = Table::new(include_bytes!("data/en-dates.zst"));
/// `code;digits;symbol;narrow symbol;name of one;name of others`, ordered by code. An empty field has the value before it,
/// the code for the symbol, and 2 for the digits.
pub(crate) static CURRENCIES: Table = Table::new(include_bytes!("data/en-currencies.zst"));
/// `zone;name;name in summer;long name;long name in summer;short name;short name in summer`, and for some zones the
/// offset of summer time in seconds. An empty name stands for the offset.
pub(crate) static ZONES: Table = Table::new(include_bytes!("data/zones.zst"));
/// The identifiers that `Intl.supportedValuesOf("timeZone")` lists, one to a line.
pub(crate) static ZONE_LIST: Table = Table::new(include_bytes!("data/zone-list.zst"));
/// `type;code`, a tab and the name, as `Intl.DisplayNames` says it, ordered by what is before the tab.
pub(crate) static NAMES: Table = Table::new(include_bytes!("data/en-names.zst"));
