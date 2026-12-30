//! What the linker knew about the runtime: its sections, and the references between them.

use crate::elf::{ADDRESS_LIMIT, ALIGNMENT_LIMIT, is_within, u32_at, u64_at};
use crate::{Error, Rules, macho};
use core::ops::Range;

const MAGIC: &[u8] = b"LOKMACUT";
const VERSION: u32 = 5;
const TRAILER_BYTES: usize = 32;
const STREAMS: usize = 10;

/// How many bytes of an executable are tables: nothing if it has none. No header of the executable names them, and a
/// program that is packed into it does not need them.
pub fn length_of_tables(executable: &[u8]) -> usize {
    place_of_tables(executable).len()
}

/// Where an executable has its tables: at its end, or in front of the signature of a Mach-O executable, behind which nothing
/// may stand.
pub(crate) fn place_of_tables(executable: &[u8]) -> Range<usize> {
    let end = macho::start_of_signature(executable).unwrap_or(executable.len());
    let length = || {
        let start = end.checked_sub(TRAILER_BYTES)?;
        let trailer = &executable[start..end];
        let packed = usize::try_from(u64_at(trailer, 8).ok()?).ok()?;
        (trailer.ends_with(MAGIC) && packed <= start).then(|| packed + TRAILER_BYTES)
    };
    end - length().unwrap_or(0)..end
}

/// How a place refers to its target. The numbers are those of `Kind` in `scripts/build/lokma/cut-tables.ts`.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum ReferenceKind {
    /// Eight bytes with the address of the target.
    Absolute64,
    /// Four bytes with the address of the target.
    Absolute32,
    /// Four bytes with the distance from the place to the target.
    Relative32,
    /// Four bytes with the distance to a place that keeps its address, as the entry of the global offset table for the
    /// target does.
    ToUnmoved32,
    /// The source needs the target, and no byte says so.
    Mark,
    /// A branch or a call of arm64 (`src/lokma/cut/arm64.rs`, as all that follow).
    Branch26,
    /// ADRP: the page of the address, [`Reference::addend`] behind the start of the target.
    Page21,
    /// An addition, a load or a store with the 12 bits of the address below its page.
    Offset12,
    /// A branch under a condition.
    Branch19,
    /// A branch that tests one bit.
    Branch14,
    /// ADR.
    Adr21,
    /// A load from an address that is near.
    Literal19,
    /// ADRP with the page of a place that keeps its address. The 12 bits below need no reference.
    ToUnmovedPage21,
}

impl ReferenceKind {
    fn read(byte: u8) -> Result<Self, Error> {
        Ok(match byte {
            0 => Self::Absolute64,
            1 => Self::Absolute32,
            2 => Self::Relative32,
            3 => Self::ToUnmoved32,
            4 => Self::Mark,
            5 => Self::Branch26,
            6 => Self::Page21,
            7 => Self::Offset12,
            8 => Self::Branch19,
            9 => Self::Branch14,
            10 => Self::Adr21,
            11 => Self::Literal19,
            12 => Self::ToUnmovedPage21,
            _ => return Err(Error::MalformedTables),
        })
    }

    /// How many bytes of the source the reference takes.
    pub fn width(self) -> usize {
        match self {
            Self::Absolute64 => 8,
            Self::Mark => 0,
            _ => 4,
        }
    }

    /// Whether it stands in an instruction of arm64.
    pub(crate) fn is_in_instruction(self) -> bool {
        !matches!(
            self,
            Self::Absolute64 | Self::Absolute32 | Self::Relative32 | Self::ToUnmoved32 | Self::Mark
        )
    }

    /// Whether the place that it leads to never moves, so that only its own place counts.
    pub(crate) fn is_to_unmoved(self) -> bool {
        matches!(self, Self::ToUnmoved32 | Self::ToUnmovedPage21)
    }
}

/// A piece of the runtime that the linker placed as a whole.
#[derive(Debug, Clone, Copy)]
pub struct Section {
    pub address: u64,
    pub size: u64,
    pub alignment: u64,
    /// The section of the executable that it is a part of, as an index into [`Tables::outputs`].
    pub output: u32,
    first_reference: u32,
}

#[derive(Debug, Clone, Copy)]
pub struct Reference {
    /// Where the reference stands, from the start of its section.
    pub offset: u32,
    pub kind: ReferenceKind,
    /// The section that it needs, as an index into [`Tables::sections`]. The address that it has may lie outside of it.
    pub target: u32,
    /// Of [`ReferenceKind::Page21`]: how far behind the start of its target the address lies whose page it has. Zero for the
    /// others, whose bytes say it.
    pub addend: i32,
}

/// The sections are in the order of their addresses, and no two of them overlap.
#[derive(Debug, Default)]
pub struct Tables {
    pub outputs: Vec<Box<[u8]>>,
    pub sections: Vec<Section>,
    references: Vec<Reference>,
}

impl Tables {
    /// Reads the tables that stand behind the end of `runtime`, and the rules for a cut that come with them.
    pub fn read(runtime: &[u8]) -> Result<(Self, Rules), Error> {
        let tables = &runtime[place_of_tables(runtime)];
        if tables.is_empty() {
            return Err(Error::NoTables);
        }
        let (packed, trailer) = tables.split_at(tables.len() - TRAILER_BYTES);
        let version = u32_at(trailer, 16)?;
        if version != VERSION {
            return Err(Error::OtherVersion(version));
        }
        let unpacked = bun_zstd::decompress_alloc(packed).map_err(|_| Error::MalformedTables)?;
        if unpacked.len() as u64 != u64_at(trailer, 0)? {
            return Err(Error::MalformedTables);
        }
        let length = u64_at(&unpacked, 0).map_err(|_| Error::MalformedTables)?;
        let (tables, rules) = usize::try_from(length)
            .ok()
            .and_then(|length| unpacked[8..].split_at_checked(length))
            .ok_or(Error::MalformedTables)?;
        let tables = Self::decode(tables)?;
        let rules = Rules::decode(rules, tables.sections.len())?;
        Ok((tables, rules))
    }

    pub(crate) fn decode(bytes: &[u8]) -> Result<Self, Error> {
        let mut lengths = Stream(bytes);
        if lengths.number()? != STREAMS as u64 {
            return Err(Error::MalformedTables);
        }
        let mut sizes = [0; STREAMS];
        for size in &mut sizes {
            *size = lengths.length()?;
        }
        let mut rest = lengths.0;
        let mut streams = [Stream(&[]); STREAMS];
        for (stream, size) in streams.iter_mut().zip(sizes) {
            let (part, after) = rest.split_at_checked(size).ok_or(Error::MalformedTables)?;
            *stream = Stream(part);
            rest = after;
        }
        let [
            mut names,
            mut output,
            mut gap,
            mut size,
            mut alignment,
            mut count,
            mut offset,
            mut kind,
            mut target,
            mut addend,
        ] = streams;
        let section_count = names.length()?;
        let output_count = names.length()?;
        if section_count > bytes.len() || output_count > bytes.len() {
            return Err(Error::MalformedTables);
        }
        let mut tables = Self::default();
        for _ in 0..output_count {
            let length = names.length()?;
            tables.outputs.push(names.take(length)?.into());
        }
        tables.sections.reserve_exact(section_count);
        tables.references.reserve_exact(kind.0.len());
        let mut end = 0_u64;
        for index in 0..section_count {
            let section = Section {
                address: end
                    .checked_add_signed(gap.signed()?)
                    .ok_or(Error::MalformedTables)?,
                size: size.number()?,
                alignment: 1_u64
                    .checked_shl(alignment.length()? as u32)
                    .filter(|&alignment| alignment <= ALIGNMENT_LIMIT)
                    .ok_or(Error::MalformedTables)?,
                output: output.length()? as u32,
                first_reference: tables.references.len() as u32,
            };
            if section.address < end
                || !is_within(section.address, section.size, ADDRESS_LIMIT)
                || section.output as usize >= output_count
            {
                return Err(Error::MalformedTables);
            }
            end = section.address + section.size;
            let mut place = 0_u32;
            for _ in 0..count.number()? {
                place = u32::try_from(offset.number()?)
                    .ok()
                    .and_then(|step| place.checked_add(step))
                    .ok_or(Error::MalformedTables)?;
                let kind = ReferenceKind::read(kind.take(1)?[0])?;
                let target = (index as i64)
                    .checked_add(target.signed()?)
                    .filter(|&target| (0..section_count as i64).contains(&target));
                if u64::from(place) + kind.width() as u64 > section.size
                    && kind != ReferenceKind::Mark
                {
                    return Err(Error::MalformedTables);
                }
                tables.references.push(Reference {
                    offset: place,
                    kind,
                    target: target.ok_or(Error::MalformedTables)? as u32,
                    addend: match kind {
                        ReferenceKind::Page21 => {
                            i32::try_from(addend.signed()?).map_err(|_| Error::MalformedTables)?
                        }
                        _ => 0,
                    },
                });
            }
            tables.sections.push(section);
        }
        Ok(tables)
    }

    #[cfg(test)]
    pub(crate) fn of(outputs: &[&str], sections: &[(u64, u64, u64, u32, &[Reference])]) -> Self {
        let mut tables = Self {
            outputs: outputs.iter().map(|name| name.as_bytes().into()).collect(),
            ..Self::default()
        };
        for &(address, size, alignment, output, references) in sections {
            tables.sections.push(Section {
                address,
                size,
                alignment,
                output,
                first_reference: tables.references.len() as u32,
            });
            tables.references.extend_from_slice(references);
        }
        tables
    }

    /// The references that stand in a section, in the order of their places.
    pub fn references_of(&self, section: usize) -> &[Reference] {
        let start = self.sections[section].first_reference as usize;
        let end = self
            .sections
            .get(section + 1)
            .map_or(self.references.len(), |next| next.first_reference as usize);
        &self.references[start..end]
    }

    /// The sections that begin in `addresses`.
    pub(crate) fn range_in(&self, addresses: Range<u64>) -> Range<usize> {
        let first = |address| self.sections.partition_point(|section| section.address < address);
        first(addresses.start)..first(addresses.end)
    }

    /// The section that has the byte at `address`.
    pub fn section_at(&self, address: u64) -> Option<usize> {
        let after = self
            .sections
            .partition_point(|section| section.address <= address);
        let index = after.checked_sub(1)?;
        let section = &self.sections[index];
        (address < section.address + section.size).then_some(index)
    }
}

/// Numbers of seven bits a byte, the lowest first.
#[derive(Clone, Copy)]
pub(crate) struct Stream<'a>(pub(crate) &'a [u8]);

impl<'a> Stream<'a> {
    pub(crate) fn take(&mut self, length: usize) -> Result<&'a [u8], Error> {
        let (taken, rest) = self
            .0
            .split_at_checked(length)
            .ok_or(Error::MalformedTables)?;
        self.0 = rest;
        Ok(taken)
    }

    pub(crate) fn number(&mut self) -> Result<u64, Error> {
        let mut value = 0;
        for shift in (0..63).step_by(7) {
            let byte = self.take(1)?[0];
            value |= u64::from(byte & 0x7F) << shift;
            if byte < 0x80 {
                return Ok(value);
            }
        }
        Err(Error::MalformedTables)
    }

    pub(crate) fn length(&mut self) -> Result<usize, Error> {
        u32::try_from(self.number()?)
            .map(|value| value as usize)
            .map_err(|_| Error::MalformedTables)
    }

    pub(crate) fn signed(&mut self) -> Result<i64, Error> {
        let value = self.number()?;
        Ok((value >> 1) as i64 ^ -((value & 1) as i64))
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn stream_of(numbers: &[u8]) -> Stream<'_> {
        Stream(numbers)
    }

    #[test]
    fn numbers_have_seven_bits_a_byte() {
        assert_eq!(stream_of(&[0x7F]).number(), Ok(127));
        assert_eq!(stream_of(&[0x80, 0x01]).number(), Ok(128));
        assert_eq!(stream_of(&[3]).signed(), Ok(-2));
        assert_eq!(stream_of(&[4]).signed(), Ok(2));
        assert_eq!(stream_of(&[0x80]).number(), Err(Error::MalformedTables));
    }

    #[test]
    fn a_length_beyond_the_file_is_no_table() {
        let mut trailer = vec![0; 8];
        trailer.extend_from_slice(&[0xFF; 8]);
        trailer.extend_from_slice(&[0; 8]);
        trailer.extend_from_slice(MAGIC);
        assert_eq!(length_of_tables(&trailer), 0);
    }

    #[test]
    fn what_is_no_table_is_refused() {
        assert_eq!(Tables::read(b"").err(), Some(Error::NoTables));
        assert_eq!(Tables::read(&[0; 64]).err(), Some(Error::NoTables));
        let mut trailer = vec![0; 100];
        trailer.extend_from_slice(&[9; 8]);
        trailer.extend_from_slice(&20_u64.to_le_bytes());
        trailer.extend_from_slice(&7_u32.to_le_bytes());
        trailer.extend_from_slice(&[0; 4]);
        trailer.extend_from_slice(MAGIC);
        assert_eq!(length_of_tables(&trailer), 52);
        assert_eq!(length_of_tables(&trailer[81..]), 0);
        assert_eq!(Tables::read(&trailer).err(), Some(Error::OtherVersion(7)));
        assert_eq!(Tables::decode(&[9, 0]).err(), Some(Error::MalformedTables));
    }
}
