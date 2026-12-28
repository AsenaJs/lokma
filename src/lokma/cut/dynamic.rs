//! The tables that the dynamic linker reads, without the names of functions that a cut leaves out.
//!
//! A runtime exports more than nine hundred functions for native add-ons. The names of those that a program does not have
//! lead nowhere, and take more room than the names that the runtime itself asks for.

use std::collections::BTreeMap;

use crate::Error;
use crate::compact::align_up;
use crate::elf::{Image, SectionHeader, put, u16_at, u32_at, u64_at};

const SYMBOL_BYTES: usize = 24;
const RELOCATION_BYTES: usize = 24;
const DYNAMIC_ENTRY_BYTES: usize = 16;
/// The entries of `.dynamic` whose value is a place in `.dynstr`: `DT_NEEDED`, `DT_SONAME`, `DT_RPATH`, `DT_RUNPATH`.
const NAMES: [u64; 4] = [1, 14, 15, 29];
const SIZE_OF_NAMES: u64 = 10;
/// In the order in which the linker writes them, with the entry of `.dynamic` that has the address of each.
const TABLES: [(&[u8], u64); 9] = [
    (b".dynsym", 6),
    (b".gnu.version", 0x6FFF_FFF0),
    (b".gnu.version_d", 0x6FFF_FFFC),
    (b".gnu.version_r", 0x6FFF_FFFE),
    (b".gnu.hash", 0x6FFF_FEF5),
    (b".hash", 4),
    (b".dynstr", 5),
    (b".rela.dyn", 7),
    (b".rela.plt", 23),
];

/// One of [`TABLES`] in the new file.
struct Table {
    name: &'static [u8],
    entry: u64,
    address: u64,
    bytes: Vec<u8>,
}

pub(crate) struct DynamicTables {
    tables: Vec<Table>,
    /// The new number of each symbol that stays.
    symbols: Vec<Option<u32>>,
    names: Names,
    start: u64,
    pub(crate) end: u64,
    /// Where they end in the old file.
    pub(crate) old_end: u64,
}

/// `.dynstr` with the names that are still in use.
struct Names {
    bytes: Vec<u8>,
    places: BTreeMap<u32, u32>,
}

impl Names {
    fn place_of(&mut self, old: &[u8], at: u32) -> Result<u32, Error> {
        if let Some(&place) = self.places.get(&at) {
            return Ok(place);
        }
        let name = text_at(old, at)?;
        let place = self.bytes.len() as u32;
        self.bytes.extend_from_slice(name);
        self.bytes.push(0);
        self.places.insert(at, place);
        Ok(place)
    }

    fn replace(&mut self, old: &[u8], table: &mut [u8], at: usize) -> Result<(), Error> {
        let place = self.place_of(old, u32_at(table, at)?)?;
        put(table, at, place.to_le_bytes());
        Ok(())
    }
}

fn text_at(names: &[u8], at: u32) -> Result<&[u8], Error> {
    let rest = names.get(at as usize..).ok_or(Error::NotAnExecutable)?;
    rest.split(|&byte| byte == 0)
        .next()
        .filter(|name| name.len() < rest.len())
        .ok_or(Error::NotAnExecutable)
}

/// The hash of a name in `.gnu.hash`.
fn hash_of(name: &[u8]) -> u32 {
    name.iter().fold(5381, |hash: u32, &byte| {
        hash.wrapping_mul(33).wrapping_add(byte.into())
    })
}

impl DynamicTables {
    /// `is_left_out` tells whether the cut leaves out what a symbol is the name of, by the address of the symbol. `None` if
    /// the tables do not stand one behind the other: then they stay as they are.
    pub(crate) fn plan(
        image: &Image<'_>,
        is_left_out: impl Fn(u64) -> bool,
    ) -> Result<Option<Self>, Error> {
        let mut sections = Vec::new();
        for (name, entry) in TABLES {
            let Some(section) = image.section(name) else {
                return Ok(None);
            };
            sections.push((name, entry, section, image.bytes_of(section)?));
        }
        let is_apart = |pair: &[(&[u8], u64, &SectionHeader, &[u8])]| {
            let end = pair[0].2.address + pair[0].2.size;
            align_up(end, 8) != align_up(pair[1].2.address, 8)
        };
        let (first, last) = (sections[0].2, sections[sections.len() - 1].2);
        let inside = first.address..last.address + last.size;
        let is_shared = image
            .programs
            .iter()
            .any(|program| program.address > inside.start && program.address < inside.end);
        if sections.windows(2).any(is_apart) || is_shared {
            return Ok(None);
        }
        let old = |name: &[u8]| {
            let mut found = sections.iter().filter(|section| section.0 == name);
            found.next().map_or(&[][..], |section| section.3)
        };
        let symbols = old(b".dynsym");
        let count = symbols.len() / SYMBOL_BYTES;
        let mut stays = vec![true; count];
        for (index, symbol) in symbols.chunks_exact(SYMBOL_BYTES).enumerate().skip(1) {
            let address = u64_at(symbol, 8)?;
            stays[index] = u16_at(symbol, 6)? == 0 || !is_left_out(address);
        }
        for name in [&b".rela.dyn"[..], b".rela.plt"] {
            for relocation in old(name).chunks_exact(RELOCATION_BYTES) {
                let symbol = u32_at(relocation, 12)? as usize;
                *stays.get_mut(symbol).ok_or(Error::NotAnExecutable)? = true;
            }
        }
        let mut next = 0;
        let numbers: Vec<Option<u32>> = stays
            .iter()
            .map(|&stays| {
                stays.then(|| {
                    next += 1;
                    next - 1
                })
            })
            .collect();
        let mut names = Names {
            bytes: vec![0],
            places: BTreeMap::from([(0, 0)]),
        };
        let first_hashed = u32_at(old(b".gnu.hash"), 4)? as usize;
        let mut tables = Vec::new();
        for (name, entry, _, bytes) in &sections {
            let bytes = match *name {
                b".dynsym" => {
                    let mut kept = keep_rows(bytes, SYMBOL_BYTES, &stays);
                    for at in (0..kept.len()).step_by(SYMBOL_BYTES) {
                        names.replace(old(b".dynstr"), &mut kept, at)?;
                    }
                    kept
                }
                b".gnu.version" => keep_rows(bytes, 2, &stays),
                b".gnu.version_d" => {
                    let mut table = bytes.to_vec();
                    rename_versions(&mut table, [12, 16], 0, 4, |table, at| {
                        names.replace(old(b".dynstr"), table, at)
                    })?;
                    table
                }
                b".gnu.version_r" => {
                    let mut table = bytes.to_vec();
                    let mut files = Vec::new();
                    rename_versions(&mut table, [8, 12], 8, 12, |table, at| {
                        names.replace(old(b".dynstr"), table, at)
                    })?;
                    walk(&table, 0, 12, |at| files.push(at + 4))?;
                    for at in files {
                        names.replace(old(b".dynstr"), &mut table, at)?;
                    }
                    table
                }
                b".gnu.hash" => {
                    let unhashed = stays.iter().take(first_hashed).filter(|&&stays| stays);
                    let unhashed = unhashed.count() as u32;
                    let mut hashes = Vec::new();
                    let rows = symbols.chunks_exact(SYMBOL_BYTES).zip(&stays);
                    for (symbol, _) in rows.skip(first_hashed).filter(|&(_, &stays)| stays) {
                        let name = text_at(old(b".dynstr"), u32_at(symbol, 0)?)?;
                        hashes.push(hash_of(name));
                    }
                    one_chain(unhashed, &hashes)
                }
                b".hash" => one_list(next),
                b".dynstr" => Vec::new(),
                _ => {
                    let mut table = bytes.to_vec();
                    for relocation in table.chunks_exact_mut(RELOCATION_BYTES) {
                        let symbol = u32_at(relocation, 12)? as usize;
                        let number = numbers[symbol].ok_or(Error::NotAnExecutable)?;
                        put(relocation, 12, number.to_le_bytes());
                    }
                    table
                }
            };
            tables.push(Table {
                name,
                entry: *entry,
                address: 0,
                bytes,
            });
        }
        let dynamic = image
            .section(b".dynamic")
            .ok_or(Error::Missing("section .dynamic"))?;
        for entry in image.bytes_of(dynamic)?.chunks_exact(DYNAMIC_ENTRY_BYTES) {
            if NAMES.contains(&u64_at(entry, 0)?) {
                names.place_of(old(b".dynstr"), u32_at(entry, 8)?)?;
            }
        }
        let mut end = first.address;
        for table in &mut tables {
            if table.name == b".dynstr" {
                table.bytes.clone_from(&names.bytes);
            }
            table.address = align_up(end, 8);
            end = table.address + table.bytes.len() as u64;
        }
        Ok(Some(Self {
            tables,
            symbols: numbers,
            names,
            start: first.address,
            end,
            old_end: last.address + last.size,
        }))
    }

    /// The new place of a table and its size.
    pub(crate) fn place_of(&self, name: &[u8]) -> Option<(u64, u64)> {
        let mut tables = self.tables.iter().filter(|table| table.name == name);
        let table = tables.next()?;
        Some((table.address, table.bytes.len() as u64))
    }

    /// The new number of a symbol. `None`: it is not there any more.
    pub(crate) fn symbol(&self, old: usize) -> Option<usize> {
        let number = self.symbols.get(old).copied().flatten();
        number.map(|number| number as usize)
    }

    /// Writes the tables over the old ones, `offset_of` says where in `file`, and `.dynamic` at `dynamic`.
    pub(crate) fn write(
        &self,
        file: &mut [u8],
        offset_of: impl Fn(u64) -> usize,
        end: u64,
        dynamic: core::ops::Range<usize>,
    ) -> Result<(), Error> {
        file[offset_of(self.start)..offset_of(end)].fill(0);
        for table in &self.tables {
            let at = offset_of(table.address);
            file[at..at + table.bytes.len()].copy_from_slice(&table.bytes);
        }
        for at in dynamic.step_by(DYNAMIC_ENTRY_BYTES) {
            let kind = u64_at(file, at)?;
            let value = if NAMES.contains(&kind) {
                let place = self.names.places.get(&u32_at(file, at + 8)?);
                u64::from(*place.ok_or(Error::NotAnExecutable)?)
            } else if kind == SIZE_OF_NAMES {
                self.names.bytes.len() as u64
            } else if let Some(table) = self.tables.iter().find(|table| table.entry == kind) {
                table.address
            } else {
                continue;
            };
            put(file, at + 8, value.to_le_bytes());
        }
        Ok(())
    }
}

fn keep_rows(table: &[u8], size: usize, stays: &[bool]) -> Vec<u8> {
    let rows = table.chunks_exact(size).zip(stays);
    rows.filter(|&(_, &stays)| stays)
        .flat_map(|(row, _)| row)
        .copied()
        .collect()
}

/// Calls `visit` with each entry of a list whose entries have the distance to the next one at `next`.
fn walk(
    table: &[u8],
    start: usize,
    next: usize,
    mut visit: impl FnMut(usize),
) -> Result<(), Error> {
    let mut at = start;
    for _ in 0..table.len() {
        visit(at);
        match u32_at(table, at + next)? {
            0 => return Ok(()),
            distance => at += distance as usize,
        }
    }
    Err(Error::NotAnExecutable)
}

/// The versions in `.gnu.version_d` and `.gnu.version_r` have a list of names each: `inner` is where an entry has the
/// distance to it and to the next entry, `name` and `next` are the same for the entries of that list.
fn rename_versions(
    table: &mut [u8],
    inner: [usize; 2],
    name: usize,
    next: usize,
    mut rename: impl FnMut(&mut [u8], usize) -> Result<(), Error>,
) -> Result<(), Error> {
    let mut lists = Vec::new();
    walk(table, 0, inner[1], |at| lists.push(at))?;
    let mut places = Vec::new();
    for at in lists {
        let first = at + u32_at(table, at + inner[0])? as usize;
        walk(table, first, next, |at| places.push(at + name))?;
    }
    for at in places {
        rename(table, at)?;
    }
    Ok(())
}

/// `.gnu.hash` with one chain, and a filter that lets every name through.
fn one_chain(first: u32, hashes: &[u32]) -> Vec<u8> {
    let mut table = Vec::new();
    let start = if hashes.is_empty() { 0 } else { first };
    for value in [1, first, 1, 0, u32::MAX, u32::MAX, start] {
        table.extend_from_slice(&value.to_le_bytes());
    }
    for (index, hash) in hashes.iter().enumerate() {
        let is_last = u32::from(index + 1 == hashes.len());
        table.extend_from_slice(&(hash & !1 | is_last).to_le_bytes());
    }
    table
}

/// `.hash` with all symbols in one list.
fn one_list(count: u32) -> Vec<u8> {
    let first = u32::from(count > 1);
    let links = (0..count).map(|index| match index {
        0 => 0,
        _ if index + 1 == count => 0,
        _ => index + 1,
    });
    [1, count, first]
        .into_iter()
        .chain(links)
        .flat_map(u32::to_le_bytes)
        .collect()
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn a_filter_that_lets_everything_through_leads_to_each_name() {
        let hashes = [hash_of(b"environ"), hash_of(b"stdout")];
        let table = one_chain(7, &hashes);
        let word = |index: usize| u32_at(&table, index * 4).unwrap();
        assert_eq!([word(0), word(1), word(2), word(6)], [1, 7, 1, 7]);
        assert_eq!([word(4), word(5)], [u32::MAX; 2]);
        assert_eq!([word(7), word(8)], [hashes[0] & !1, hashes[1] | 1]);
        assert_eq!(one_chain(7, &[]).len(), 28);
        assert_eq!(u32_at(&one_chain(7, &[]), 24), Ok(0));
    }

    #[test]
    fn one_list_has_every_symbol() {
        let table = one_list(4);
        let words: Vec<u32> = (0..table.len())
            .step_by(4)
            .map(|at| u32_at(&table, at).unwrap())
            .collect();
        assert_eq!(words, [1, 4, 1, 0, 2, 3, 0]);
        assert_eq!(one_list(1).len(), 16);
    }

    #[test]
    fn a_name_that_is_used_twice_stands_once() {
        let mut names = Names {
            bytes: vec![0],
            places: BTreeMap::from([(0, 0)]),
        };
        let old = b"\0gone\0stays\0";
        assert_eq!(names.place_of(old, 6), Ok(1));
        assert_eq!(names.place_of(old, 6), Ok(1));
        assert_eq!(names.place_of(old, 0), Ok(0));
        assert_eq!(names.bytes, b"\0stays\0");
        assert_eq!(names.place_of(old, 40), Err(Error::NotAnExecutable));
        assert!(names.place_of(b"no end", 0).is_ok());
        assert_eq!(names.place_of(b"no end", 1), Err(Error::NotAnExecutable));
    }

    #[test]
    fn a_list_that_leads_out_of_its_table_is_refused() {
        let table = [4_u32.to_le_bytes(), 0_u32.to_le_bytes()].concat();
        let mut seen = Vec::new();
        assert_eq!(walk(&table, 0, 0, |at| seen.push(at)), Ok(()));
        assert_eq!(seen, [0, 4]);
        let table = 40_u32.to_le_bytes();
        assert_eq!(walk(&table, 0, 0, |_| ()), Err(Error::NotAnExecutable));
    }
}
