//! `--trim-locales`: cuts the data of the other languages out of the package that `src/icu/sys/lokma_package.rs` reads.
//!
//! The languages table is `u32 count`, then per language its code in four bytes and the offset to its table. A table of
//! items is `u32 count`, then four words per item, the first two the offset to the frame and its length. An offset counts
//! from its own place, and 0 stands for what is gone.

use bun_exe_format::cut_model::{Contents, RemovableBytes};
use bun_exe_format::image::{AddressRange, ImageEditor};
use bun_sort::SharedSort;

use crate::error::TrimInternalError;

/// Which languages an executable keeps, and where the runtime that it is built from has its tables.
#[derive(Clone, PartialEq, Eq, Debug)]
pub struct KeptLanguages {
    /// Two or three letters each, with zeros behind them.
    pub codes: Vec<[u8; 4]>,
    /// The distance from the state of the removable features to the languages table.
    pub to_languages: i64,
    /// The same to the table of the items that all languages share.
    pub to_shared: i64,
}

const MOST_LANGUAGES: u32 = 1000;
const MOST_ITEMS: u32 = 100_000;

fn read<const SIZE: usize>(
    editor: &mut ImageEditor<'_>,
    start: u64,
) -> Result<[u8; SIZE], TrimInternalError> {
    let end = start + SIZE as u64;
    let bytes = editor.bytes_at_mut(AddressRange { start, end });
    let bytes = bytes.and_then(|bytes| bytes.first_chunk().copied());
    bytes.ok_or(TrimInternalError::MalformedIcuData)
}

fn read_count(
    editor: &mut ImageEditor<'_>,
    table: u64,
    most: u32,
) -> Result<u64, TrimInternalError> {
    let count = u32::from_le_bytes(read(editor, table)?);
    match (1..=most).contains(&count) {
        true => Ok(count.into()),
        false => Err(TrimInternalError::MalformedIcuData),
    }
}

/// Where the offset at `place` leads.
fn follow(editor: &mut ImageEditor<'_>, place: u64) -> Result<Option<u64>, TrimInternalError> {
    let offset = i32::from_le_bytes(read(editor, place)?);
    let target = place.checked_add_signed(offset.into());
    let target = target.ok_or(TrimInternalError::MalformedIcuData)?;
    Ok((offset != 0).then_some(target))
}

fn frames_of(
    editor: &mut ImageEditor<'_>,
    table: u64,
) -> Result<Vec<AddressRange>, TrimInternalError> {
    let mut frames = Vec::new();
    for index in 0..read_count(editor, table, MOST_ITEMS)? {
        let record = table + 4 + 16 * index;
        let length = u32::from_le_bytes(read(editor, record + 4)?);
        if let Some(start) = follow(editor, record)?
            && length > 0
        {
            let end = start + u64::from(length);
            frames.push(AddressRange { start, end });
        }
    }
    Ok(frames)
}

fn is_code(code: [u8; 4]) -> bool {
    let length = code.iter().take_while(|letter| letter.is_ascii_lowercase()).count();
    matches!(length, 2 | 3) && code[length..].iter().all(|byte| *byte == 0)
}

/// Takes the other languages out of the table, and returns the ranges that nothing leads to any more. The linker lays
/// equal items on one another, so what a language that stays or the shared table has stays too.
pub(crate) fn remove_languages(
    editor: &mut ImageEditor<'_>,
    state: u64,
    kept: &KeptLanguages,
) -> Result<Vec<RemovableBytes>, TrimInternalError> {
    let at = |distance: i64| {
        let place = state.checked_add_signed(distance);
        place.ok_or(TrimInternalError::MalformedIcuData)
    };
    let languages = at(kept.to_languages)?;
    let mut used = frames_of(editor, at(kept.to_shared)?)?;
    let mut unused = Vec::new();
    let mut places = Vec::new();
    let mut previous = [0; 4];
    for index in 0..read_count(editor, languages, MOST_LANGUAGES)? {
        let record = languages + 4 + 8 * index;
        let code: [u8; 4] = read(editor, record)?;
        if !is_code(code) || code <= previous {
            return Err(TrimInternalError::MalformedIcuData);
        }
        previous = code;
        let Some(table) = follow(editor, record + 4)? else {
            continue;
        };
        let frames = frames_of(editor, table)?;
        if kept.codes.contains(&code) {
            used.extend(frames);
        } else {
            unused.extend(frames);
            places.push(record + 4);
        }
    }
    for start in places {
        let end = start + 4;
        let place = editor.bytes_at_mut(AddressRange { start, end });
        place.ok_or(TrimInternalError::MalformedIcuData)?.fill(0);
    }
    Ok(without(unused, used))
}

/// The ranges of `unused` that touch none of `used`, each once and in order.
fn without(mut unused: Vec<AddressRange>, mut used: Vec<AddressRange>) -> Vec<RemovableBytes> {
    used.shared_sort_unstable_by_key(|range| range.start);
    unused.shared_sort_unstable_by_key(|range| (range.start, range.end));
    let is_used = |range: &AddressRange| {
        let next = used.partition_point(|other| other.end <= range.start);
        used.get(next).is_some_and(|other| other.start < range.end)
    };
    let mut result: Vec<RemovableBytes> = Vec::new();
    for range in unused {
        let follows = result.last().is_none_or(|last| last.range.end <= range.start);
        if follows && !is_used(&range) {
            result.push(RemovableBytes {
                range,
                contents: Contents::Data,
                can_be_cut: true,
                can_be_filled: true,
            });
        }
    }
    result
}

#[cfg(test)]
mod tests {
    use super::*;

    fn range(start: u64, end: u64) -> AddressRange {
        AddressRange { start, end }
    }

    #[test]
    fn what_a_kept_language_has_stays() {
        let unused = vec![range(30, 40), range(10, 20), range(10, 20), range(20, 30)];
        let ranges = |used: Vec<AddressRange>| {
            let left = without(unused.clone(), used).into_iter();
            left.map(|item| (item.range.start, item.range.end)).collect::<Vec<_>>()
        };
        assert_eq!(ranges(Vec::new()), [(10, 20), (20, 30), (30, 40)]);
        assert_eq!(ranges(vec![range(40, 50), range(20, 30)]), [(10, 20), (30, 40)]);
        assert_eq!(ranges(vec![range(5, 11)]), [(20, 30), (30, 40)]);
    }

    #[test]
    fn a_code_has_two_or_three_letters() {
        for (code, expected) in [
            (*b"de\0\0", true),
            (*b"fil\0", true),
            (*b"d\0\0\0", false),
            (*b"d\0e\0", false),
            (*b"DE\0\0", false),
            (*b"abcd", false),
        ] {
            assert_eq!(is_code(code), expected, "{code:?}");
        }
    }
}
