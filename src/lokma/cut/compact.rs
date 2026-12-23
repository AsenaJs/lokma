//! Lays the read-only data and the code of a runtime out anew, and writes every reference to them again.
//!
//! The file that comes out has the same three segments. Its headers and the tables of the dynamic linker keep their
//! place, `.rodata` and the sections behind it follow, then the code, then the data that can be written, which keeps its
//! addresses. Sections that are not loaded (symbols, comments, the tables themselves) and unwind tables stay behind.

use core::ops::Range;

use crate::elf::{self, Image, ProgramHeader, SectionHeader, put, u16_at, u32_at, u64_at};
use crate::{Error, ReferenceKind, Tables};

const PAGE: u64 = 4096;
const LINE: u64 = 64;
/// How many bytes a new runtime may have beside twice those of the old one: more than padding between sections takes.
const SPARE_BYTES: u64 = 64 << 20;
const HEADER_BYTES: usize = 64;
const RESERVED_SECTION_NUMBERS: u16 = 0xFF00;
const DYNAMIC_INIT: u64 = 12;
const DYNAMIC_FINI: u64 = 13;
const DYNAMIC_ENTRY_BYTES: usize = 16;
const SYMBOL_BYTES: usize = 24;
const RELOCATION_BYTES: usize = 24;
const RELATIVE: u32 = 8;
const INDIRECT_RELATIVE: u32 = 37;
const THREAD_LOCAL: u8 = 6;

/// The order in which the sections of `.rodata` and of `.text` follow each other.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum Order {
    /// As the linker placed them.
    AsLinked,
    /// Mixed by a number: each section moves another way, so that a reference that was not written again shows.
    Shuffled(u64),
}

/// The runtime with its sections in `order`, without its tables.
///
/// Reads every reference of the result once more, through its headers, and compares where it leads with where the old one
/// led. One that differs is an error, and there is no result.
pub fn compact(runtime: &[u8], tables: &Tables, order: Order) -> Result<Vec<u8>, Error> {
    let image = Image::read(runtime)?;
    let layout = Layout::plan(&image, tables, order)?;
    let mut file = layout.copy(&image, tables)?;
    layout.write_references(&image, tables, &mut file)?;
    layout.write_dynamic_tables(&image, tables, &mut file)?;
    layout.write_headers(&image, tables, &mut file)?;
    layout.check(&image, tables, &file)?;
    Ok(file)
}

fn align_up(value: u64, alignment: u64) -> u64 {
    value.next_multiple_of(alignment.max(1))
}

#[derive(Clone, Copy)]
struct Segments {
    read_only: ProgramHeader,
    code: ProgramHeader,
    writable: ProgramHeader,
}

impl Segments {
    fn of(image: &Image<'_>) -> Result<Self, Error> {
        let only = |name, is_wanted: fn(&ProgramHeader) -> bool| {
            let mut found = image.programs.iter().filter(|program| is_wanted(program));
            found
                .next()
                .copied()
                .filter(|_| found.next().is_none())
                .ok_or(Error::Missing(name))
        };
        let segments = Self {
            read_only: only("single read-only segment", ProgramHeader::is_read_only)?,
            code: only("single segment of code", ProgramHeader::is_code)?,
            writable: only("single writable segment", ProgramHeader::is_writable)?,
        };
        let Self {
            read_only,
            code,
            writable,
        } = segments;
        let is_as_linked = read_only.offset == 0
            && read_only.file_size == read_only.memory_size
            && code.file_size == code.memory_size
            && read_only.address + read_only.memory_size <= code.address
            && code.address + code.memory_size <= writable.address;
        if !is_as_linked {
            return Err(Error::Damaged("the segments do not follow each other"));
        }
        Ok(segments)
    }

    /// Every loaded section with bytes is in a segment, `.rodata` behind the headers in the read-only one, and `.text`
    /// in the one of code.
    fn check_sections(
        &self,
        image: &Image<'_>,
        data: &SectionHeader,
        text: &SectionHeader,
    ) -> Result<(), Error> {
        let is_stray = image
            .sections
            .iter()
            .filter(|section| section.is_loaded() && section.has_bytes())
            .any(|section| {
                !image
                    .programs
                    .iter()
                    .any(|program| program.kind == elf::LOAD && program.holds(section))
            });
        if is_stray {
            return Err(Error::Damaged("a section is in no segment"));
        }
        let headers_end = image.programs.last().map_or(HEADER_BYTES, |program| {
            (program.at + elf::PROGRAM_HEADER_BYTES).max(HEADER_BYTES)
        });
        let is_data_placed = self.read_only.holds(data)
            && data.address - self.read_only.address >= headers_end as u64;
        if !is_data_placed || !self.code.holds(text) {
            return Err(Error::Damaged(".rodata or .text is not in its segment"));
        }
        Ok(())
    }
}

/// A section of the executable that moves as a whole.
struct Block {
    old: Range<u64>,
    new: Range<u64>,
}

struct Layout {
    segments: Segments,
    /// The new address of each section of the tables.
    addresses: Vec<u64>,
    /// `.rodata`, `.text`, and every other section of their segments that does not keep its address.
    blocks: Vec<Block>,
    read_only_end: u64,
    code: Range<u64>,
    code_offset: u64,
    writable_offset: u64,
}

impl Layout {
    fn plan(image: &Image<'_>, tables: &Tables, order: Order) -> Result<Self, Error> {
        let segments = Segments::of(image)?;
        let data = image
            .section(b".rodata")
            .ok_or(Error::Missing("section .rodata"))?;
        let text = image
            .section(b".text")
            .ok_or(Error::Missing("section .text"))?;
        segments.check_sections(image, data, text)?;
        let mut layout = Self {
            addresses: tables
                .sections
                .iter()
                .map(|section| section.address)
                .collect(),
            blocks: Vec::new(),
            read_only_end: 0,
            code: 0..0,
            code_offset: 0,
            writable_offset: 0,
            segments,
        };
        let Segments {
            read_only,
            code,
            writable,
        } = layout.segments;
        let is_behind_data = |section: &&SectionHeader| {
            section.address > data.address && *section.name != *b".eh_frame"
        };
        layout.read_only_end = layout.place(
            image,
            tables,
            order,
            data,
            data.address,
            &read_only,
            is_behind_data,
        )?;
        let base = read_only.address;
        layout.code_offset = align_up(layout.read_only_end - base, LINE);
        let start = base + layout.code_offset + PAGE;
        let is_not_text = |section: &&SectionHeader| section.address != text.address;
        let end = layout.place(image, tables, order, text, start, &code, is_not_text)?;
        layout.code = start..end;
        let is_cut_off = tables.sections.iter().any(|section| {
            let part = section.address..section.address + section.size;
            layout.blocks.iter().any(|Block { old, .. }| {
                let is_inside = old.start <= part.start && part.end <= old.end;
                !is_inside && part.start < old.end && old.start < part.end
            })
        });
        if is_cut_off {
            return Err(Error::MalformedTables);
        }
        let room = writable.address / PAGE * PAGE;
        if align_up(end, PAGE) > room {
            return Err(Error::NoRoom(end - room));
        }
        let code_end = layout.code_offset + (end - start);
        layout.writable_offset =
            code_end + (writable.address % PAGE + PAGE - code_end % PAGE) % PAGE;
        Ok(layout)
    }

    /// Places the parts of `main` from `start` on, and behind them the other sections of `segment` that `is_moved`
    /// names. Gives the end.
    fn place(
        &mut self,
        image: &Image<'_>,
        tables: &Tables,
        order: Order,
        main: &SectionHeader,
        start: u64,
        segment: &ProgramHeader,
        is_moved: impl Fn(&&SectionHeader) -> bool,
    ) -> Result<u64, Error> {
        let mut parts: Vec<usize> = (0..tables.sections.len())
            .filter(|&index| main.contains(tables.sections[index].address))
            .collect();
        if let Order::Shuffled(seed) = order {
            shuffle(&mut parts, seed);
        }
        let mut end = start;
        for part in parts {
            let section = &tables.sections[part];
            end = align_up(end, section.alignment);
            self.addresses[part] = end;
            end += section.size;
        }
        self.blocks.push(Block {
            old: main.address..main.address + main.size,
            new: start..end,
        });
        let loaded = segment.address..segment.address + segment.memory_size;
        for section in image
            .sections
            .iter()
            .filter(|section| section.is_loaded() && loaded.contains(&section.address))
            .filter(|section| section.address != main.address)
            .filter(is_moved)
        {
            end = align_up(end, section.alignment);
            for (address, part) in self.addresses.iter_mut().zip(&tables.sections) {
                if section.contains(part.address) {
                    *address = end + (part.address - section.address);
                }
            }
            self.blocks.push(Block {
                old: section.address..section.address + section.size,
                new: end..end + section.size,
            });
            end += section.size;
        }
        Ok(end)
    }

    /// Where the byte at the new `address` stands in the new file.
    fn offset_of(&self, address: u64) -> usize {
        let writable = self.segments.writable.address;
        let offset = if address >= writable {
            address - writable + self.writable_offset
        } else if address >= self.code.start {
            address - self.code.start + self.code_offset
        } else {
            address - self.segments.read_only.address
        };
        offset as usize
    }

    /// The new address of what stood at `address`: a place in a section, or one that never moves.
    fn moved(&self, image: &Image<'_>, tables: &Tables, address: u64) -> Result<u64, Error> {
        if let Some(index) = tables.section_at(address) {
            return Ok(address - tables.sections[index].address + self.addresses[index]);
        }
        let is_moved = self
            .blocks
            .iter()
            .any(|block| (block.old.start..=block.old.end).contains(&address));
        let is_known = image.sections.iter().any(|section| {
            section.is_loaded()
                && (section.address..=section.address + section.size).contains(&address)
        });
        if is_moved || !is_known {
            return Err(Error::UnknownAddress(address));
        }
        Ok(address)
    }

    /// The new file with the bytes of every section at their new places, as they were.
    fn copy(&self, image: &Image<'_>, tables: &Tables) -> Result<Vec<u8>, Error> {
        let writable = &self.segments.writable;
        let size = self.writable_offset + writable.file_size;
        let mut file = Vec::new();
        if size > 2 * image.data.len() as u64 + SPARE_BYTES
            || file.try_reserve_exact(size as usize).is_err()
        {
            return Err(Error::TooLarge(size));
        }
        file.resize(size as usize, 0);
        let mut copy = |from: usize, to: usize, size: u64| {
            let bytes = image
                .data
                .get(from..from + size as usize)
                .ok_or(Error::NotAnExecutable)?;
            file[to..to + bytes.len()].copy_from_slice(bytes);
            Ok(())
        };
        let read_only = &self.segments.read_only;
        let unmoved = self.blocks[0].old.start - read_only.address;
        copy(read_only.offset as usize, 0, unmoved)?;
        copy(
            writable.offset as usize,
            self.writable_offset as usize,
            writable.file_size,
        )?;
        for (section, &address) in tables.sections.iter().zip(&self.addresses) {
            if self
                .blocks
                .iter()
                .any(|block| block.old.contains(&section.address))
            {
                let from = image
                    .offset_of(section.address)
                    .ok_or(Error::UnknownAddress(section.address))?;
                copy(from, self.offset_of(address), section.size)?;
            }
        }
        Ok(file)
    }

    /// The sections with their references that have bytes in the file.
    fn sources<'t>(
        &'t self,
        image: &'t Image<'_>,
        tables: &'t Tables,
    ) -> impl Iterator<Item = (usize, usize)> + 't {
        tables
            .sections
            .iter()
            .enumerate()
            .filter(|&(index, _)| !tables.references_of(index).is_empty())
            .filter_map(|(index, section)| Some((index, image.offset_of(section.address)?)))
    }

    fn write_references(
        &self,
        image: &Image<'_>,
        tables: &Tables,
        file: &mut [u8],
    ) -> Result<(), Error> {
        let shift_of =
            |index: usize| self.addresses[index] as i64 - tables.sections[index].address as i64;
        for (source, _) in self.sources(image, tables) {
            let start = self.offset_of(self.addresses[source]);
            for reference in tables.references_of(source) {
                let at = start + reference.offset as usize;
                let place = self.addresses[source] + u64::from(reference.offset);
                let shift = shift_of(reference.target as usize);
                match reference.kind {
                    ReferenceKind::Mark => {}
                    ReferenceKind::Absolute64 => {
                        let value = u64_at(file, at)?.wrapping_add_signed(shift);
                        put(file, at, value.to_le_bytes());
                    }
                    ReferenceKind::Absolute32
                    | ReferenceKind::Relative32
                    | ReferenceKind::ToUnmoved32 => {
                        let by = match reference.kind {
                            ReferenceKind::Absolute32 => shift,
                            ReferenceKind::Relative32 => shift - shift_of(source),
                            _ => -shift_of(source),
                        };
                        let value = i64::from(u32_at(file, at)?.cast_signed()) + by;
                        let value = i32::try_from(value).map_err(|_| Error::OutOfReach(place))?;
                        put(file, at, value.to_le_bytes());
                    }
                }
            }
        }
        Ok(())
    }

    /// What the dynamic linker reads: the start and end functions, the exported symbols, and relocations that have an
    /// address as their value.
    fn write_dynamic_tables(
        &self,
        image: &Image<'_>,
        tables: &Tables,
        file: &mut [u8],
    ) -> Result<(), Error> {
        let mut rewrite = |at: usize| -> Result<(), Error> {
            let address = u64_at(file, at)?;
            put(file, at, self.moved(image, tables, address)?.to_le_bytes());
            Ok(())
        };
        for (name, entry_bytes, value_at) in [
            (".dynamic", DYNAMIC_ENTRY_BYTES, 8),
            (".dynsym", SYMBOL_BYTES, 8),
            (".rela.dyn", RELOCATION_BYTES, 16),
            (".rela.plt", RELOCATION_BYTES, 16),
        ] {
            let Some(section) = image.section(name.as_bytes()) else {
                continue;
            };
            let is_moved = self.blocks.iter().any(|block| {
                block.old.start < section.address + section.size && section.address < block.old.end
            });
            if !section.is_loaded() || is_moved {
                return Err(Error::Moves(name));
            }
            if !section.has_bytes() {
                return Err(Error::Damaged("a dynamic table has no bytes"));
            }
            let start = self.offset_of(section.address);
            for (index, entry) in image
                .bytes_of(section)?
                .chunks_exact(entry_bytes)
                .enumerate()
            {
                let has_address = match entry_bytes {
                    DYNAMIC_ENTRY_BYTES => {
                        matches!(u64_at(entry, 0)?, DYNAMIC_INIT | DYNAMIC_FINI)
                    }
                    _ if name == ".dynsym" => {
                        u64_at(entry, value_at)? != 0 && entry[4] & 15 != THREAD_LOCAL
                    }
                    _ => matches!(u32_at(entry, 8)?, RELATIVE | INDIRECT_RELATIVE),
                };
                if has_address {
                    rewrite(start + index * entry_bytes + value_at)?;
                }
            }
        }
        Ok(())
    }

    fn write_headers(
        &self,
        image: &Image<'_>,
        tables: &Tables,
        file: &mut Vec<u8>,
    ) -> Result<(), Error> {
        let Segments {
            read_only,
            code,
            writable,
        } = &self.segments;
        put(
            file,
            0x18,
            self.moved(image, tables, image.entry)?.to_le_bytes(),
        );
        for program in &image.programs {
            let mut program = *program;
            if program.at == read_only.at {
                program.file_size = self.read_only_end - read_only.address;
                program.memory_size = program.file_size;
            } else if program.at == code.at {
                program.offset = self.code_offset;
                program.address = self.code.start;
                program.file_size = self.code.end - self.code.start;
                program.memory_size = program.file_size;
            } else if program.address >= writable.address {
                let inside = program
                    .offset
                    .checked_sub(writable.offset)
                    .ok_or(Error::Damaged("a segment of data is in front of the data"))?;
                program.offset = inside + self.writable_offset;
            } else if self
                .blocks
                .iter()
                .any(|block| block.old.contains(&program.address))
            {
                return Err(Error::Missing("segment for a section that moves"));
            }
            program.write(file);
        }
        self.write_section_headers(image, file)
    }

    /// The headers of the loaded sections and of the names, which the packer of a program and debuggers read. The
    /// exported symbols name their sections by the number of the header.
    fn write_section_headers(&self, image: &Image<'_>, file: &mut Vec<u8>) -> Result<(), Error> {
        let is_kept = |section: &SectionHeader| {
            section.is_loaded() && *section.name != *b".eh_frame" || section.kind == 0
        };
        let mut number = 0;
        let numbers: Vec<u32> = image
            .sections
            .iter()
            .map(|section| {
                let own = number;
                number += u32::from(is_kept(section));
                if is_kept(section) { own } else { 0 }
            })
            .collect();
        let number_of = |old: u32| numbers.get(old as usize).copied().unwrap_or(0);
        if let Some(symbols) = image.section(b".dynsym") {
            let start = self.offset_of(symbols.address);
            for index in 0..image.bytes_of(symbols)?.len() / SYMBOL_BYTES {
                let at = start + index * SYMBOL_BYTES + 6;
                let old = u16_at(file, at)?;
                if old != 0 && old < RESERVED_SECTION_NUMBERS {
                    put(file, at, (number_of(old.into()) as u16).to_le_bytes());
                }
            }
        }
        let mut names = vec![0];
        let mut headers = Vec::new();
        for section in image.sections.iter().filter(|section| is_kept(section)) {
            let mut section = section.clone();
            section.link = number_of(section.link);
            if section.flags & 0x40 != 0 {
                section.info = number_of(section.info);
            }
            if section.kind != 0 {
                self.move_header(&mut section);
            }
            let name = if section.name.is_empty() {
                0
            } else {
                names.len() as u32
            };
            if name != 0 {
                names.extend_from_slice(&section.name);
                names.push(0);
            }
            section.write(name, &mut headers);
        }
        let names_name = names.len() as u32;
        names.extend_from_slice(b".shstrtab\0");
        let own = SectionHeader {
            name: Box::default(),
            kind: elf::STRING_TABLE,
            flags: 0,
            address: 0,
            offset: file.len() as u64,
            size: names.len() as u64,
            link: 0,
            info: 0,
            alignment: 1,
            entry_size: 0,
        };
        own.write(names_name, &mut headers);
        file.extend_from_slice(&names);
        file.resize(file.len().next_multiple_of(8), 0);
        let headers_at = file.len() as u64;
        file.extend_from_slice(&headers);
        put(file, 0x28, headers_at.to_le_bytes());
        let count = (headers.len() / elf::SECTION_HEADER_BYTES) as u16;
        put(file, 0x3C, count.to_le_bytes());
        put(file, 0x3E, (count - 1).to_le_bytes());
        Ok(())
    }

    fn move_header(&self, section: &mut SectionHeader) {
        if let Some(block) = self
            .blocks
            .iter()
            .find(|block| block.old.start == section.address)
        {
            section.address = block.new.start;
            section.size = block.new.end - block.new.start;
        }
        section.offset = if section.has_bytes() {
            self.offset_of(section.address) as u64
        } else {
            let writable = &self.segments.writable;
            section.offset.max(writable.offset) - writable.offset + self.writable_offset
        };
    }

    /// Follows each reference of the new file by its own headers, as the kernel and the processor would.
    fn check(&self, image: &Image<'_>, tables: &Tables, file: &[u8]) -> Result<(), Error> {
        let result = Image::read(file)?;
        for (source, old_start) in self.sources(image, tables) {
            let old_address = tables.sections[source].address;
            let new_address = self.addresses[source];
            let new_start = result
                .offset_of(new_address)
                .ok_or(Error::UnknownAddress(new_address))?;
            for reference in tables.references_of(source) {
                let offset = reference.offset as usize;
                let target = reference.target as usize;
                let led_to = |data, start: usize, address: u64| -> Result<u64, Error> {
                    let place = address + offset as u64;
                    Ok(match reference.kind {
                        ReferenceKind::Mark => 0,
                        ReferenceKind::Absolute64 => u64_at(data, start + offset)?,
                        ReferenceKind::Absolute32 => {
                            i64::from(u32_at(data, start + offset)?.cast_signed()).cast_unsigned()
                        }
                        ReferenceKind::Relative32 | ReferenceKind::ToUnmoved32 => place
                            .wrapping_add_signed(i64::from(
                                u32_at(data, start + offset)?.cast_signed(),
                            )),
                    })
                };
                let before = led_to(image.data, old_start, old_address)?;
                let actual = led_to(file, new_start, new_address)?;
                let expected = match reference.kind {
                    ReferenceKind::Mark | ReferenceKind::ToUnmoved32 => before,
                    _ => before
                        .wrapping_sub(tables.sections[target].address)
                        .wrapping_add(self.addresses[target]),
                };
                if actual != expected {
                    return Err(Error::WrongReference {
                        place: new_address + offset as u64,
                        actual,
                        expected,
                    });
                }
            }
        }
        Ok(())
    }
}

/// Fisher and Yates' exchange, with the numbers of the SplitMix64 generator: seeds that are close to each other give
/// orders that have nothing in common.
fn shuffle(items: &mut [usize], seed: u64) {
    let mut state = seed;
    for end in (1..items.len()).rev() {
        state = state.wrapping_add(0x9E37_79B9_7F4A_7C15);
        let mut number = state;
        number = (number ^ (number >> 30)).wrapping_mul(0xBF58_476D_1CE4_E5B9);
        number = (number ^ (number >> 27)).wrapping_mul(0x94D0_49BB_1331_11EB);
        number ^= number >> 31;
        items.swap(end, (number % (end as u64 + 1)) as usize);
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::{Reference, length_of_tables};

    const BASE: u64 = 0x20_0000;
    const DATA: u64 = 0x20_1000;
    const CODE: u64 = 0x20_4040;
    const WRITABLE: u64 = 0x20_8080;

    /// Two sections of data, two of code, and one that can be written:
    ///
    /// - `.rodata` has a pointer to the second function, and bytes that nothing refers to,
    /// - the first function reads the first data and calls the second function, by distance,
    /// - the second function has the address of the first in four bytes, and reads the writable data by distance,
    /// - the writable data has a pointer to eight bytes in front of the second data.
    fn runtime() -> (Vec<u8>, Tables) {
        runtime_with(&[])
    }

    /// Name, kind, flags, address, offset and size of a section header.
    type Header<'a> = (&'a str, u32, u64, u64, u64, u64);

    /// [`runtime`] with more section headers, in front of the others.
    fn runtime_with(extra: &[Header<'_>]) -> (Vec<u8>, Tables) {
        let mut file = vec![0; 0x3000];
        file[..8].copy_from_slice(b"\x7fELF\x02\x01\x01\0");
        let segments = [
            (4_u32, 0_u64, BASE, 0x1030_u64),
            (5, 0x1040, CODE, 0x40),
            (6, 0x1080, WRITABLE, 0x10),
        ];
        put(&mut file, 0x10, 2_u16.to_le_bytes());
        put(&mut file, 0x12, 62_u16.to_le_bytes());
        put(&mut file, 0x18, CODE.to_le_bytes());
        put(&mut file, 0x20, 64_u64.to_le_bytes());
        put(&mut file, 0x38, (segments.len() as u16).to_le_bytes());
        for (index, (flags, offset, address, size)) in segments.into_iter().enumerate() {
            let at = 64 + index * elf::PROGRAM_HEADER_BYTES;
            put(&mut file, at, elf::LOAD.to_le_bytes());
            put(&mut file, at + 4, flags.to_le_bytes());
            for (field, value) in [(8, offset), (16, address), (32, size), (40, size)] {
                put(&mut file, at + field, value.to_le_bytes());
            }
        }
        put(&mut file, 0x1000, (CODE + 0x20).to_le_bytes());
        file[0x1020..0x1030].copy_from_slice(b"bytes of nobody.");
        let distance = |from: u64, to: u64| (to as i64 - from as i64) as i32;
        put(&mut file, 0x1040, distance(CODE, DATA).to_le_bytes());
        put(
            &mut file,
            0x1044,
            distance(CODE + 4, CODE + 0x20).to_le_bytes(),
        );
        put(&mut file, 0x1060, (CODE as u32).to_le_bytes());
        put(
            &mut file,
            0x1064,
            distance(CODE + 0x24, WRITABLE).to_le_bytes(),
        );
        put(&mut file, 0x1080, (DATA + 0x18).to_le_bytes());

        let mut names = vec![0];
        let mut headers = vec![0; elf::SECTION_HEADER_BYTES];
        let others = [
            (".rodata", 1, 2, DATA, 0x1000, 0x30),
            (".text", 1, 6, CODE, 0x1040, 0x40),
            (".data", 1, 3, WRITABLE, 0x1080, 0x10),
            (".comment", 1, 0, 0, 0x2000, 8),
            (".shstrtab", elf::STRING_TABLE, 0, 0, 0x2010, 0x80),
        ];
        for &(name, kind, flags, address, offset, size) in extra.iter().chain(&others) {
            let header = SectionHeader {
                name: name.as_bytes().into(),
                kind,
                flags,
                address,
                offset,
                size,
                link: 0,
                info: 0,
                alignment: 1,
                entry_size: 0,
            };
            header.write(names.len() as u32, &mut headers);
            names.extend_from_slice(name.as_bytes());
            names.push(0);
        }
        file[0x2010..0x2010 + names.len()].copy_from_slice(&names);
        let headers_at = file.len() as u64;
        put(&mut file, 0x28, headers_at.to_le_bytes());
        let count = (others.len() + extra.len() + 1) as u16;
        put(&mut file, 0x3C, count.to_le_bytes());
        put(&mut file, 0x3E, (count - 1).to_le_bytes());
        file.extend_from_slice(&headers);

        let to = |offset, kind, target| Reference {
            offset,
            kind,
            target,
        };
        let tables = Tables::of(
            &[".rodata", ".text", ".data"],
            &[
                (DATA, 8, 8, 0, &[to(0, ReferenceKind::Absolute64, 3)]),
                (DATA + 0x20, 0x10, 16, 0, &[]),
                (
                    CODE,
                    0x20,
                    16,
                    1,
                    &[
                        to(0, ReferenceKind::Relative32, 0),
                        to(4, ReferenceKind::Relative32, 3),
                    ],
                ),
                (
                    CODE + 0x20,
                    0x20,
                    16,
                    1,
                    &[
                        to(0, ReferenceKind::Absolute32, 2),
                        to(4, ReferenceKind::ToUnmoved32, 3),
                        to(8, ReferenceKind::Mark, 1),
                    ],
                ),
                (WRITABLE, 8, 8, 2, &[to(0, ReferenceKind::Absolute64, 1)]),
            ],
        );
        (file, tables)
    }

    fn word(image: &Image<'_>, address: u64) -> u64 {
        u64_at(image.data, image.offset_of(address).unwrap()).unwrap()
    }

    fn follow(image: &Image<'_>, place: u64) -> u64 {
        let distance = (word(image, place) as u32).cast_signed();
        place.wrapping_add_signed(i64::from(distance))
    }

    #[test]
    fn every_order_leads_to_the_same_places() {
        let (file, tables) = runtime();
        let mut entries = Vec::new();
        for order in [Order::AsLinked]
            .into_iter()
            .chain((1..9).map(Order::Shuffled))
        {
            let result = compact(&file, &tables, order).unwrap();
            let image = Image::read(&result).unwrap();
            let first = image.entry;
            let data = follow(&image, first);
            let second = follow(&image, first + 4);
            assert_eq!(word(&image, data), second);
            assert_eq!(word(&image, second) as u32, first as u32);
            assert_eq!(follow(&image, second + 4), WRITABLE);
            let text = image.offset_of(word(&image, WRITABLE) + 8).unwrap();
            assert_eq!(&result[text..text + 16], b"bytes of nobody.");
            entries.push(first);
        }
        entries.dedup();
        assert!(entries.len() > 1);
    }

    #[test]
    fn every_seed_gives_another_order() {
        let mut orders: Vec<Vec<usize>> = (0..64)
            .map(|seed| {
                let mut items: Vec<usize> = (0..100).collect();
                shuffle(&mut items, seed);
                items
            })
            .collect();
        for order in &orders {
            let mut items = order.clone();
            items.sort_unstable();
            assert!(items.into_iter().eq(0..100));
        }
        orders.sort_unstable();
        orders.dedup();
        assert_eq!(orders.len(), 64);
    }

    #[test]
    fn only_loaded_sections_and_their_names_stay() {
        let (file, tables) = runtime();
        let result = compact(&file, &tables, Order::AsLinked).unwrap();
        let image = Image::read(&result).unwrap();
        let names: Vec<_> = image
            .sections
            .iter()
            .map(|section| &*section.name)
            .collect();
        assert_eq!(
            names,
            [&b""[..], b".rodata", b".text", b".data", b".shstrtab"]
        );
        for section in &image.sections[1..4] {
            assert_eq!(
                image.offset_of(section.address),
                Some(section.offset as usize)
            );
        }
    }

    /// [`runtime`] with what the dynamic linker reads, and unwind tables in front of the code in the section headers:
    /// symbols in the code, without a section, with an absolute value and in the writable data.
    fn runtime_with_dynamic_tables() -> (Vec<u8>, Tables) {
        let (mut file, tables) = runtime_with(&[
            (".dynsym", 11, 2, BASE + 0x200, 0x200, 120),
            (".eh_frame", 1, 2, BASE + 0x300, 0x300, 0x10),
            (".rela.dyn", 4, 2, BASE + 0x400, 0x400, 24),
            (".dynamic", 6, 2, BASE + 0x500, 0x500, 32),
        ]);
        for (index, section, value) in [
            (1, 6_u16, CODE),
            (2, 0xFFF1, 0),
            (3, 0, 0),
            (4, 7, WRITABLE),
        ] {
            let at = 0x200 + index * SYMBOL_BYTES;
            put(&mut file, at + 6, section.to_le_bytes());
            put(&mut file, at + 8, value.to_le_bytes());
        }
        put(&mut file, 0x400, WRITABLE.to_le_bytes());
        put(&mut file, 0x408, u64::from(RELATIVE).to_le_bytes());
        put(&mut file, 0x410, (CODE + 0x20).to_le_bytes());
        put(&mut file, 0x500, DYNAMIC_INIT.to_le_bytes());
        put(&mut file, 0x508, CODE.to_le_bytes());
        (file, tables)
    }

    #[test]
    fn what_the_dynamic_linker_reads_follows_the_sections() {
        let (file, tables) = runtime_with_dynamic_tables();
        let result = compact(&file, &tables, Order::Shuffled(1)).unwrap();
        let image = Image::read(&result).unwrap();
        let names: Vec<_> = image
            .sections
            .iter()
            .map(|section| &*section.name)
            .collect();
        assert_eq!(names[5], b".text");
        assert_eq!(names[6], b".data");
        let symbols: Vec<_> = (0..5)
            .map(|index| u16_at(&result, 0x200 + index * SYMBOL_BYTES + 6).unwrap())
            .collect();
        assert_eq!(symbols, [0, 5, 0xFFF1, 0, 6]);
        let second = follow(&image, image.entry + 4);
        assert_eq!(u64_at(&result, 0x200 + SYMBOL_BYTES + 8), Ok(image.entry));
        assert_eq!(u64_at(&result, 0x410), Ok(second));
        assert_eq!(u64_at(&result, 0x508), Ok(image.entry));
    }

    #[test]
    fn a_dynamic_table_in_a_part_that_moves_is_an_error() {
        for (name, size) in [
            (".dynamic", 16),
            (".dynsym", 24),
            (".rela.dyn", 24),
            (".rela.plt", 24),
        ] {
            let (file, tables) = runtime_with(&[(name, 1, 2, DATA, 0x1000, size)]);
            assert_eq!(
                compact(&file, &tables, Order::AsLinked),
                Err(Error::Moves(name))
            );
        }
    }

    #[test]
    fn a_dynamic_table_whose_header_does_not_lead_to_its_bytes_is_an_error() {
        let (file, tables) = runtime_with_dynamic_tables();
        let headers = 0x3000;
        for (number, field, value) in [(1, 4, elf::NO_BITS), (3, 24, 0x600)] {
            let mut damaged = file.clone();
            let at = headers + number * elf::SECTION_HEADER_BYTES + field;
            put(&mut damaged, at, value.to_le_bytes());
            assert!(matches!(
                compact(&damaged, &tables, Order::Shuffled(1)),
                Err(Error::Damaged(_))
            ));
        }
    }

    /// The nine streams of numbers that the build writes, those of `gap` and `target` with their signs folded in.
    fn streams_of(tables: &Tables) -> [Vec<u64>; 9] {
        let folded = |value: i64| ((value << 1) ^ (value >> 63)).cast_unsigned();
        let mut streams: [Vec<u64>; 9] = Default::default();
        let [
            names,
            output,
            gap,
            size,
            alignment,
            count,
            offset,
            kind,
            target,
        ] = &mut streams;
        names.push(tables.sections.len() as u64);
        names.push(tables.outputs.len() as u64);
        for name in &tables.outputs {
            names.push(name.len() as u64);
            names.extend(name.iter().map(|&byte| u64::from(byte)));
        }
        let mut end = 0;
        for (index, section) in tables.sections.iter().enumerate() {
            output.push(section.output.into());
            gap.push(folded(section.address as i64 - end as i64));
            end = section.address + section.size;
            size.push(section.size);
            alignment.push(section.alignment.trailing_zeros().into());
            count.push(tables.references_of(index).len() as u64);
            let mut before = 0;
            for reference in tables.references_of(index) {
                offset.push(u64::from(reference.offset - before));
                before = reference.offset;
                kind.push(reference.kind as u64);
                target.push(folded(i64::from(reference.target) - index as i64));
            }
        }
        streams
    }

    fn encode(streams: &[Vec<u64>; 9]) -> Vec<u8> {
        fn number(mut value: u64, out: &mut Vec<u8>) {
            while value >= 0x80 {
                out.push(value as u8 | 0x80);
                value >>= 7;
            }
            out.push(value as u8);
        }
        let mut lengths = Vec::new();
        let mut parts = Vec::new();
        number(streams.len() as u64, &mut lengths);
        for stream in streams {
            let start = parts.len();
            for &value in stream {
                number(value, &mut parts);
            }
            number((parts.len() - start) as u64, &mut lengths);
        }
        lengths.extend_from_slice(&parts);
        lengths
    }

    const DAMAGE: [u8; 4] = [0xFF, 0x80, 0x3F, 0];

    #[test]
    fn a_damaged_runtime_gives_a_result_or_an_error() {
        let (file, tables) = runtime_with_dynamic_tables();
        for at in 0..file.len() {
            for width in [1, 2, 4, 8] {
                for byte in DAMAGE {
                    let mut damaged = file.clone();
                    damaged[at..file.len().min(at + width)].fill(byte);
                    if damaged != file {
                        let _ = compact(&damaged, &tables, Order::Shuffled(1));
                    }
                }
            }
        }
    }

    #[test]
    fn damaged_tables_give_a_result_or_an_error() {
        let (file, tables) = runtime_with_dynamic_tables();
        let streams = streams_of(&tables);
        let whole = encode(&streams);
        let decoded = Tables::decode(&whole).unwrap();
        assert_eq!(
            compact(&file, &decoded, Order::Shuffled(1)),
            compact(&file, &tables, Order::Shuffled(1))
        );
        let try_with = |bytes: &[u8]| {
            if let Ok(damaged) = Tables::decode(bytes) {
                let _ = compact(&file, &damaged, Order::Shuffled(1));
            }
        };
        for (stream, numbers) in streams.iter().enumerate() {
            for index in 0..numbers.len() {
                for value in [
                    0,
                    0x7F,
                    0x80,
                    0xFF,
                    1 << 29,
                    u64::from(u32::MAX),
                    1 << 32,
                    1 << 46,
                    1 << 47,
                    u64::MAX >> 1,
                ] {
                    let mut damaged = streams.clone();
                    damaged[stream][index] = value;
                    try_with(&encode(&damaged));
                }
            }
        }
        for at in 0..whole.len() {
            for byte in DAMAGE {
                let mut damaged = whole.clone();
                damaged[at] = byte;
                try_with(&damaged);
            }
            try_with(&whole[..at]);
        }
        let mut carrier = file.clone();
        carrier.extend_from_slice(&whole);
        let length = (whole.len() as u64).to_le_bytes();
        carrier.extend_from_slice(&length);
        carrier.extend_from_slice(&length);
        carrier.extend_from_slice(&1_u64.to_le_bytes());
        carrier.extend_from_slice(b"LOKMACUT");
        assert_eq!(length_of_tables(&carrier), whole.len() + 32);
        for at in carrier.len() - 32..carrier.len() {
            for width in [1, 8] {
                for byte in DAMAGE {
                    let mut damaged = carrier.clone();
                    damaged[at..carrier.len().min(at + width)].fill(byte);
                    assert!(length_of_tables(&damaged) <= damaged.len());
                    assert!(Tables::read(&damaged).is_err());
                }
            }
        }
    }

    #[test]
    fn numbers_beyond_their_limits_are_refused() {
        let (_, tables) = runtime();
        let streams = streams_of(&tables);
        for (stream, index, value) in [
            (2, 0, 1 << 48),
            (2, 1, 1),
            (3, 0, 1 << 47),
            (4, 0, 63),
            (4, 0, 31),
            (6, 5, 1 << 32),
        ] {
            let mut damaged = streams.clone();
            damaged[stream][index] = value;
            assert_eq!(
                Tables::decode(&encode(&damaged)).err(),
                Some(Error::MalformedTables),
                "stream {stream}, number {index}, value {value}"
            );
        }
        let mark = Reference {
            offset: 0,
            kind: ReferenceKind::Mark,
            target: 0,
        };
        let mut marks = streams_of(&Tables::of(&[".rodata"], &[(DATA, 8, 8, 0, &[mark; 3])]));
        marks[6].fill(u64::MAX >> 1);
        assert_eq!(
            Tables::decode(&encode(&marks)).err(),
            Some(Error::MalformedTables)
        );
    }

    #[test]
    fn what_cannot_be_is_refused() {
        let (file, tables) = runtime();
        let headers = 0x3000;
        let with = |at: usize, value: u64| {
            let mut damaged = file.clone();
            put(&mut damaged, at, value.to_le_bytes());
            compact(&damaged, &tables, Order::AsLinked)
        };
        for (at, value) in [
            (64 + 8, u64::MAX),
            (headers + 64 + 16, BASE - 0x1000),
            (headers + 64 + 16, BASE + 0x10),
            (headers + 2 * 64 + 48, 1 << 63),
        ] {
            assert!(
                matches!(with(at, value), Err(Error::Damaged(_))),
                "{at:#x} {value:#x}"
            );
        }
        for (address, size) in [(CODE + 0x20, 0x1000), (DATA - 1, 0x10)] {
            let across_an_end = Tables::of(&[".rodata", ".text"], &[(address, size, 1, 1, &[])]);
            assert_eq!(
                compact(&file, &across_an_end, Order::AsLinked),
                Err(Error::MalformedTables)
            );
        }
        let mut far = file.clone();
        let data_far_away = (1_u64 << 40) + 0x80;
        put(&mut far, 64 + 2 * 56 + 16, data_far_away.to_le_bytes());
        put(&mut far, headers + 3 * 64 + 16, data_far_away.to_le_bytes());
        let spread = Tables::of(&[".rodata"], &[(DATA, 8, 1 << 30, 0, &[])]);
        assert!(matches!(
            compact(&far, &spread, Order::AsLinked),
            Err(Error::TooLarge(_))
        ));
    }

    #[test]
    fn what_does_not_fit_or_is_unknown_is_an_error() {
        let (mut file, tables) = runtime();
        assert_eq!(
            compact(&file[..100], &tables, Order::AsLinked),
            Err(Error::NotAnExecutable)
        );
        put(&mut file, 0x18, (CODE + 0x40).to_le_bytes());
        assert_eq!(
            compact(&file, &tables, Order::AsLinked),
            Err(Error::UnknownAddress(CODE + 0x40))
        );
        let large = Tables::of(
            &[".rodata"],
            &[(DATA, 8, 8, 0, &[]), (DATA + 8, 0x28, 0x1_0000, 0, &[])],
        );
        assert!(matches!(
            compact(&file, &large, Order::AsLinked),
            Err(Error::NoRoom(_))
        ));
    }
}
