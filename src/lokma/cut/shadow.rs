//! What a cut would leave out, as a list for a run in which everything is still there.
//!
//! In a shadow run the runtime is whole and does everything as always. `shadow.c` beside this file is loaded in front of
//! it, reads the list, and writes a line when code that would stay calls a function that would be gone, or when the
//! engine reads a built-in module that would be gone. Every such line is a condition that is wrong, or a mark that is
//! missing.
//!
//! A function that only runs because another one that would be gone calls it says nothing: in a real cut the first one had
//! already ended the program. So the list has every function, and whether it stays.
//!
//! Data that would be gone is not watched. Code that stays keeps the data that it refers to, except where the rules take
//! a section out of that (`EXPLICIT` in `rules.rs`), and those only compare its address.
//!
//! The list has numbers of four bytes, the lowest first:
//!
//! | | |
//! |---|---|
//! | `LOKMASHD` | |
//! | 1 | the version |
//! | start, end | the addresses of `.text` |
//! | three counts | of the three lists that follow |
//! | sections of `.text` | the address, doubled, and one more when it would be gone |
//! | entries | the address of every function that would be gone, as references name it |
//! | built-in modules | the address of the pointer to the text, and the length of the text |

use crate::compact::TEXT_IN_ROW;
use crate::elf::{Image, SectionHeader, u32_at, u64_at};
use crate::{Error, Kept, Reference, ReferenceKind, Rules, Tables};
use bun_sort::SortByNumber as _;

const MAGIC: &[u8] = b"LOKMASHD";
const VERSION: u32 = 1;

/// The list for a program in which `kept` would stay.
pub fn shadow(
    runtime: &[u8],
    tables: &Tables,
    rules: &Rules,
    kept: &Kept,
) -> Result<Vec<u8>, Error> {
    let image = Image::read(runtime)?;
    let text = image
        .section(b".text")
        .ok_or(Error::Missing("section .text"))?;
    let is_code = |section: usize| text.contains(tables.sections[section].address);
    let mut sections = Vec::new();
    for (index, section) in tables.sections.iter().enumerate() {
        if is_code(index) {
            sections.push(number(section.address * 2)? + u32::from(!kept.has_node(index)));
        }
    }
    let mut entries: Vec<u32> = (0..tables.sections.len())
        .filter(|&section| is_code(section) && !kept.has_node(section))
        .filter(|&section| tables.sections[section].size > 0)
        .map(|section| number(tables.sections[section].address))
        .collect::<Result<_, _>>()?;
    entries.extend(inner_entries(&image, tables, kept, text)?);
    entries.sort_numbers();
    entries.dedup();
    let mut builtins = Vec::new();
    for builtin in &rules.builtins {
        if kept.has_node(builtin.node) {
            continue;
        }
        let row = tables.sections[builtin.table].address + rules.row_of(tables, builtin) as u64;
        let at = image.offset_of(row).ok_or(Error::UnknownAddress(row))?;
        let length = u32_at(runtime, at + crate::compact::LENGTH_IN_ROW)?;
        if length > 0 {
            builtins.push(number(row + TEXT_IN_ROW as u64)?);
            builtins.push(length);
        }
    }
    let head = [
        VERSION,
        number(text.address)?,
        number(text.address + text.size)?,
        sections.len() as u32,
        entries.len() as u32,
        builtins.len() as u32 / 2,
    ];
    let mut list = MAGIC.to_vec();
    for number in head
        .iter()
        .chain(&sections)
        .chain(&entries)
        .chain(&builtins)
    {
        list.extend_from_slice(&number.to_le_bytes());
    }
    Ok(list)
}

/// The functions that would be gone and do not stand at the start of their section, as in a file written in assembly:
/// where code of another section refers to. Data does not count, because the table of a `switch` leads into a function too.
fn inner_entries(
    image: &Image<'_>,
    tables: &Tables,
    kept: &Kept,
    text: &SectionHeader,
) -> Result<Vec<u32>, Error> {
    let mut entries = Vec::new();
    for (source, section) in tables.sections.iter().enumerate() {
        if !text.contains(section.address) {
            continue;
        }
        for reference in tables.references_of(source) {
            let index = reference.target as usize;
            let target = &tables.sections[index];
            if index == source || kept.has_node(index) || !text.contains(target.address) {
                continue;
            }
            let Some(address) = target_of(image, section.address, reference)? else {
                continue;
            };
            if address > target.address && address < target.address + target.size {
                entries.push(number(address)?);
            }
        }
    }
    Ok(entries)
}

/// Where a reference leads that stands in the section at `source`. A distance counts from the end of its four bytes, as in
/// a call.
fn target_of(image: &Image<'_>, source: u64, reference: &Reference) -> Result<Option<u64>, Error> {
    let place = source + u64::from(reference.offset);
    let at = image.offset_of(place).ok_or(Error::UnknownAddress(place))?;
    Ok(match reference.kind {
        ReferenceKind::Absolute64 => Some(u64_at(image.data, at)?),
        ReferenceKind::Absolute32 => Some(u64::from(u32_at(image.data, at)?)),
        ReferenceKind::Relative32 => {
            let distance = i64::from(u32_at(image.data, at)?.cast_signed());
            Some((place + 4).wrapping_add_signed(distance))
        }
        ReferenceKind::ToUnmoved32 | ReferenceKind::Mark => None,
    })
}

fn number(value: u64) -> Result<u32, Error> {
    u32::try_from(value).map_err(|_| Error::OutOfReach(value))
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::compact::tests::{CODE, runtime};
    use crate::rules::{Stubs, flag};

    #[test]
    fn a_function_that_would_be_gone_is_watched_where_references_lead() {
        let (file, tables) = runtime();
        let explicit = flag::ROOT | flag::EXPLICIT;
        let stubs = Stubs {
            call: 2,
            throw: 2,
            nothing: 2,
            data: 1,
        };
        let rules = Rules::of(&[explicit, 0, explicit, 0, flag::ROOT], &[], stubs);
        let kept = rules.keep(&tables, []);
        let list = shadow(&file, &tables, &rules, &kept).unwrap();
        assert!(list.starts_with(b"LOKMASHD"));
        let numbers: Vec<u32> = (8..list.len())
            .step_by(4)
            .map(|at| u32_at(&list, at).unwrap())
            .collect();
        let first = CODE as u32;
        let second = first + 0x20;
        let head = [VERSION, first, first + 0x40, 2, 2, 0];
        let sections = [first * 2, second * 2 + 1];
        assert_eq!(
            numbers,
            [&head[..], &sections, &[second, second + 4]].concat()
        );
    }
}
