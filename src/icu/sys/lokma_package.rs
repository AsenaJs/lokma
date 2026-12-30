//! The package of data with quickjs-ng: the items of ICU4C's `icudt79l.dat`, each a zstd frame whose dictionary is raw
//! content, in sections that `scripts/build/lokma/icu-package.ts` writes.
//!
//! The languages table is `u32 count`, then per language its code in four bytes and the offset to its table. A table of
//! items (one per language, and one for what all share) is `u32 count`, then per item, sorted by name: the offset to the
//! frame, the frame's length, the offset to the name and its length. An offset counts from its own place. An offset of 0
//! stands for what has been left out of the executable.

use crate::common::maps::Map;
use crate::common::memory::set_oom;
use crate::common::udata::U_ICUDATA_NAME;
use crate::common::cstring::split_once;
use bun_core::{Mutex, strings};
use bun_removable_features::removable_body;
use bun_zstd_decoder::{ContentSize, Dictionary, Output, decompress, frame_content_size};
use std::cell::Cell;
use std::cmp::Ordering;
use std::sync::{LazyLock, OnceLock};

unsafe extern "C" {
    static lokma_icu_languages: u8;
    static lokma_icu_shared: u8;
    static lokma_icu_dictionary: u8;
}

const DICTIONARY_LENGTH: usize = 32768;

/// What has been unpacked, by the address of its frame. It is kept for the life of the process.
static UNPACKED: LazyLock<Mutex<Map<usize, &'static [u8]>>> =
    LazyLock::new(|| Mutex::new(Map::default()));

thread_local! {
    static REMOVED: Cell<Option<Vec<u8>>> = const { Cell::new(None) };
}

#[repr(C, align(16))]
#[derive(Clone, Copy)]
struct Aligned([u8; 16]);

enum Item {
    Frame(&'static [u8]),
    Removed,
    Missing,
}

/// Returns the records after the count of a table.
///
/// SAFETY: `table` is a table of the package, whose records are `T`. A table is aligned to 4 bytes, starts with the
/// number of its records, and is never written.
unsafe fn records<T>(table: *const u8) -> &'static [T] {
    unsafe {
        let count = table.cast::<u32>().read() as usize;
        std::slice::from_raw_parts(table.wrapping_add(4).cast(), count)
    }
}

/// Returns where the offset at `place` leads, or `None` if it is 0.
fn follow(place: *const u8, offset: i32) -> Option<*const u8> {
    (offset != 0).then(|| place.wrapping_offset(offset as isize))
}

/// Returns the code of the language that `name` belongs to, if it names a resource bundle of one.
fn language_of(name: &[u8]) -> Option<[u8; 4]> {
    let file = strings::after_last_char(name, b'/');
    let (code, _) = split_once(file.strip_suffix(b".res")?, b'_');
    if !matches!(code.len(), 2 | 3) || !code.iter().all(u8::is_ascii_lowercase) {
        return None;
    }
    let mut padded = [0; 4];
    padded.get_mut(..code.len())?.copy_from_slice(code);
    Some(padded)
}

/// Returns the table that lists `name`, or `None` if it was left out. The records of the languages table are a code and
/// an offset.
fn table_of(name: &[u8]) -> Option<*const u8> {
    let shared = &raw const lokma_icu_shared;
    let Some(code) = language_of(name) else {
        return Some(shared);
    };
    let languages = &raw const lokma_icu_languages;
    let all = unsafe { records::<([u8; 4], i32)>(languages) };
    let Ok(index) = all.binary_search_by_key(&code, |language| language.0) else {
        return Some(shared);
    };
    follow(languages.wrapping_add(4 + 8 * index + 4), all.get(index)?.1)
}

/// The records of a table of items are four words. Their offsets lead to the name, in the section of the table, which is
/// never zeroed, and to the frame, which has the length that the record states. All of it is never written.
fn locate(name: &[u8]) -> Item {
    let Some(name) = name
        .strip_prefix(U_ICUDATA_NAME)
        .and_then(|name| name.strip_prefix(b"/"))
    else {
        return Item::Missing;
    };
    let Some(table) = table_of(name) else {
        return Item::Removed;
    };
    let items = unsafe { records::<[i32; 4]>(table) };
    let record = |index: usize| table.wrapping_add(4 + 16 * index);
    let (mut start, mut limit) = (0, items.len());
    while start < limit {
        let index = start + (limit - start) / 2;
        let Some(&[frame, length, its_name, name_length]) = items.get(index) else {
            break;
        };
        let other = unsafe {
            std::slice::from_raw_parts(
                record(index).wrapping_add(8).wrapping_offset(its_name as isize),
                name_length as usize,
            )
        };
        match other.cmp(name) {
            Ordering::Less => start = index + 1,
            Ordering::Greater => limit = index,
            Ordering::Equal => {
                let Some(frame) = follow(record(index), frame) else {
                    return Item::Removed;
                };
                return Item::Frame(unsafe { std::slice::from_raw_parts(frame, length as usize) });
            }
        }
    }
    Item::Missing
}

/// The frames are sound, so an error means that memory was refused. The dictionary's symbol has `DICTIONARY_LENGTH`
/// bytes. `item` is the first `size` bytes of `blocks`, and is not used again once they are leaked.
fn unpack(frame: &[u8]) -> Option<&'static [u8]> {
    let ContentSize::Known(size) = frame_content_size(frame) else {
        return None;
    };
    let size = size as usize;
    let mut blocks = Vec::new();
    blocks.try_reserve_exact(size.div_ceil(16)).ok()?;
    blocks.resize(size.div_ceil(16), Aligned([0; 16]));
    let (dictionary, item) = unsafe {
        (
            std::slice::from_raw_parts(&raw const lokma_icu_dictionary, DICTIONARY_LENGTH),
            std::slice::from_raw_parts_mut(blocks.as_mut_ptr().cast::<u8>(), size),
        )
    };
    decompress(
        frame,
        &mut Output::slice(item),
        Some(&Dictionary::raw(dictionary)),
    )
    .ok()?;
    Some(unsafe { std::slice::from_raw_parts(blocks.leak().as_ptr().cast(), size) })
}

fn unpacked(frame: &'static [u8]) -> Option<&'static [u8]> {
    let mut all = UNPACKED.lock();
    let address = frame.as_ptr().addr();
    if let Some(&item) = all.get(&address) {
        return Some(item);
    }
    all.try_reserve(1).ok()?;
    let item = unpack(frame)?;
    all.insert(address, item);
    Some(item)
}

fn note_removed(name: &[u8]) {
    let mut copy = Vec::new();
    match copy.try_reserve_exact(name.len()) {
        Ok(()) => {
            copy.extend_from_slice(name);
            REMOVED.set(Some(copy));
        }
        Err(error) => {
            set_oom(error);
        }
    }
}

/// Returns the name of the item that [`find`] was last asked for on this thread and that had been left out of the
/// executable, once.
pub fn take_removed() -> Option<Vec<u8>> {
    REMOVED.take()
}

/// Returns the code of the language that the item `name` belongs to, if it is one of a language. The list of a folder,
/// `res_index.res`, has a name like one.
///
/// The records of the languages table are a code, padded with zeros, and the offset to the table of the language.
pub fn language_of_item(name: &[u8]) -> Option<&[u8]> {
    let file = strings::after_last_char(name, b'/');
    let (code, _) = split_once(file.strip_suffix(b".res")?, b'_');
    let padded = language_of(name)?;
    let all = unsafe { records::<([u8; 4], i32)>(&raw const lokma_icu_languages) };
    all.binary_search_by_key(&padded, |language| language.0).is_ok().then_some(code)
}

/// Returns whether all data of the language were left out of the executable: `false` for a language that ICU has no data
/// of.
///
/// The records of the languages table are a code, padded with zeros, and the offset to the table of the language. A
/// program without that table does not have this function either, so whoever calls it has asked [`crate::has_icu`] before.
#[inline(never)]
pub fn is_language_removed(language: &[u8]) -> bool {
    removable_body!(IntlLanguages, Abort, {
        static HAS_ALL: OnceLock<bool> = OnceLock::new();
        let all = unsafe { records::<([u8; 4], i32)>(&raw const lokma_icu_languages) };
        if *HAS_ALL.get_or_init(|| all.iter().all(|(_, offset)| *offset != 0)) {
            return false;
        }
        let mut code = [0; 4];
        let Some(place) = code.get_mut(..language.len()) else {
            return false;
        };
        place.copy_from_slice(language);
        let found = all.binary_search_by_key(&code, |language| language.0).ok();
        found.and_then(|index| all.get(index)).is_some_and(|(_, offset)| *offset == 0)
    })
}

/// Returns the languages table and the table of the items that all languages share.
pub fn tables() -> (*const u8, *const u8) {
    (&raw const lokma_icu_languages, &raw const lokma_icu_shared)
}

/// Returns whether ICU has data of the language, wherever they are now.
///
/// The records of the languages table are a code, padded with zeros, and the offset to the table of the language.
pub fn has_language(code: [u8; 4]) -> bool {
    let all = unsafe { records::<([u8; 4], i32)>(&raw const lokma_icu_languages) };
    all.binary_search_by_key(&code, |language| language.0).is_ok()
}

/// Returns whether the item was left out of the executable. Returns `None` if there is no such item.
pub(crate) fn is_removed(name: &[u8]) -> Option<bool> {
    match locate(name) {
        Item::Frame(_) => Some(false),
        Item::Removed => Some(true),
        Item::Missing => None,
    }
}

/// Returns the item with its header, aligned to 16 bytes. Returns `None` if it is missing or was left out, or if
/// allocation fails.
pub(crate) fn find(name: &[u8]) -> Option<&'static [u8]> {
    match locate(name) {
        Item::Frame(frame) => {
            let item = unpacked(frame);
            if item.is_none() {
                set_oom(());
            }
            item
        }
        Item::Removed => {
            note_removed(name);
            None
        }
        Item::Missing => None,
    }
}
