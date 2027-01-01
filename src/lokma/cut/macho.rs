//! Lays the constants and the code of a Mach-O runtime for arm64 out anew.
//!
//! Everything moves here: `__TEXT` gets shorter, and the segments behind it follow. In the sections of [`PACKED`] each
//! section of the tables is placed by itself, all others move as a whole. The pointers in the file are links of chains that
//! the dynamic linker follows, so [`MachO::read`] puts addresses in their place, and [`Chains`] makes new chains of them.
//! The names that native add-ons ask for and the table of symbols lose what is left out.
//!
//! The result has room for a signature and none in it: whoever puts a program into it signs it
//! (`src/exe_format/macho.rs`).

use core::ops::Range;
use std::collections::BTreeSet;

use bun_core::strings;
use bun_sort::{SharedSort as _, SortByNumber as _};

use crate::compact::{Order, align_up, shuffle};
use crate::elf::{ADDRESS_LIMIT, ALIGNMENT_LIMIT, is_within, put, u16_at, u32_at, u64_at};
use crate::exports::{Export, read_exports, write_exports};
use crate::placement::{Choice, Placement, Runtime, stub_bytes};
use crate::tables::place_of_tables;
use crate::{Error, Tables};

const MAGIC: [u8; 4] = [0xCF, 0xFA, 0xED, 0xFE];
const ARM64: u32 = 0x0100_000C;
const EXECUTABLE: u32 = 2;
const HEADER_BYTES: usize = 32;
const SEGMENT_BYTES: usize = 72;
const SECTION_BYTES: usize = 80;
const SYMBOL_BYTES: usize = 16;
const PAGE: u64 = 0x4000;
const LINKEDIT: &[u8] = b"__LINKEDIT";
const NO_PAGES: &[u8] = b"__PAGEZERO";
const TEXT: &[u8] = b"__TEXT";
const ADDED_ALIGNMENT: u64 = 16;
const SIGNATURE_ALIGNMENT: usize = 16;
const EMPTY_SIGNATURE_BYTES: usize = 16;
/// The sections whose parts are placed one by one. `outputNameOf` in `scripts/build/lokma/cut-macho.ts` calls the same ones
/// `.text` and `.rodata`.
const PACKED: [&[u8]; 5] = [
    CODE,
    CONSTANTS,
    b"__TEXT,__cstring",
    b"__TEXT,__literals",
    b"__DATA_CONST,__const",
];
const CODE: &[u8] = b"__TEXT,__text";
const CONSTANTS: &[u8] = b"__TEXT,__const";
/// What `bun_trim` reads (`scripts/build/trim/linker-macho.ts`).
const TRIM_TABLE: &[u8] = b"__TEXT,__bun_trim";

mod command {
    pub(super) const SYMBOLS: u32 = 0x2;
    pub(super) const DYNAMIC_SYMBOLS: u32 = 0xB;
    pub(super) const SEGMENT: u32 = 0x19;
    pub(super) const SIGNATURE: u32 = 0x1D;
    pub(super) const MAIN: u32 = 0x8000_0028;
    pub(super) const EXPORTS: u32 = 0x8000_0033;
    pub(super) const CHAINS: u32 = 0x8000_0034;
    /// Tables for debuggers and linkers that no longer fit: where functions start, data between code, hints, and the
    /// signatures of libraries.
    pub(super) const DROPPED: [u32; 6] = [0x1E, 0x26, 0x29, 0x2B, 0x2E, 0x36];
    /// Commands with nothing that moves: libraries, the dynamic linker, paths, identity and versions.
    pub(super) const UNCHANGED: [u32; 11] = [
        0xC,
        0xE,
        0x1B,
        0x24,
        0x27,
        0x2A,
        0x32,
        0x8000_0018,
        0x8000_001C,
        0x8000_001F,
        0x8000_0023,
    ];
}

#[derive(Debug, Clone)]
struct Section {
    /// With the segment in front, as in `__TEXT,__text`.
    name: Box<[u8]>,
    /// Where its header stands in the file.
    at: usize,
    address: u64,
    size: u64,
    offset: u64,
    alignment: u64,
    has_bytes: bool,
}

#[derive(Debug, Clone)]
struct Segment {
    name: Box<[u8]>,
    at: usize,
    address: u64,
    memory_size: u64,
    offset: u64,
    file_size: u64,
    sections: Vec<Section>,
}

impl Segment {
    fn contains(&self, address: u64) -> bool {
        address >= self.address && address - self.address < self.memory_size
    }
}

/// A Mach-O executable for arm64 with its headers read, and with an address in the place of every pointer.
pub(crate) struct MachO {
    data: Vec<u8>,
    /// The kind of each load command and where it stands.
    commands: Vec<(u32, Range<usize>)>,
    segments: Vec<Segment>,
    chains: Chains,
    base: u64,
}

pub(crate) fn is_mach_o(file: &[u8]) -> bool {
    file.starts_with(&MAGIC)
}

/// The place of the first command that is `wanted`, by its kind and its place, in a file that may be anything.
fn find_command(file: &[u8], wanted: impl Fn(u32, usize) -> bool) -> Option<usize> {
    if !is_mach_o(file) {
        return None;
    }
    let mut at = HEADER_BYTES;
    for _ in 0..u32_at(file, 16).ok()? {
        if wanted(u32_at(file, at).ok()?, at) {
            return Some(at);
        }
        at = at.checked_add(u32_at(file, at + 4).ok()?.max(8) as usize)?;
    }
    None
}

/// Where the signature of a Mach-O executable begins, which is the last thing in it.
pub(crate) fn start_of_signature(file: &[u8]) -> Option<usize> {
    let at = find_command(file, |kind, _| kind == command::SIGNATURE)?;
    let start = u32_at(file, at + 8).ok()? as usize;
    (start <= file.len()).then_some(start)
}

/// Moves the end of a Mach-O executable to where its tables begin, with an empty signature there for whoever signs it
/// again. The tables are the end of the table of names (`scripts/build/shims/macho-postlink.c`), which gets shorter. Gives
/// the new length, behind which nothing is needed any more, or nothing if the file has no tables.
pub fn take_tables_out(file: &mut [u8]) -> Option<usize> {
    let tables = place_of_tables(file);
    let signature = find_command(file, |kind, _| kind == command::SIGNATURE)?;
    let linkedit = find_command(file, |kind, at| {
        kind == command::SEGMENT && name_at(file, at + 8) == Ok(LINKEDIT)
    })?;
    let symbols = find_command(file, |kind, _| kind == command::SYMBOLS)?;
    let start = tables.start.next_multiple_of(SIGNATURE_ALIGNMENT);
    let names = start.checked_sub(u32_at(file, symbols + 16).ok()? as usize)?;
    let offset = u64_at(file, linkedit + 40).ok()?;
    let size = ((start + EMPTY_SIGNATURE_BYTES) as u64).checked_sub(offset)?;
    if tables.is_empty() || start + EMPTY_SIGNATURE_BYTES > tables.end {
        return None;
    }
    put(file, symbols + 20, u32::try_from(names).ok()?.to_le_bytes());
    put(file, signature + 8, u32::try_from(start).ok()?.to_le_bytes());
    put(file, signature + 12, (EMPTY_SIGNATURE_BYTES as u32).to_le_bytes());
    put(file, linkedit + 32, align_up(size, PAGE).to_le_bytes());
    put(file, linkedit + 48, size.to_le_bytes());
    file[start..start + EMPTY_SIGNATURE_BYTES].fill(0);
    Some(start + EMPTY_SIGNATURE_BYTES)
}

fn name_at(data: &[u8], at: usize) -> Result<&[u8], Error> {
    let name = data.get(at..at + 16).ok_or(Error::NotAnExecutable)?;
    Ok(&name[..strings::index_of_char_usize(name, 0).unwrap_or(16)])
}

fn usize_of(value: u64) -> Result<usize, Error> {
    usize::try_from(value).map_err(|_| Error::NotAnExecutable)
}

impl MachO {
    pub(crate) fn read(file: &[u8]) -> Result<Self, Error> {
        let is_known = is_mach_o(file) && u32_at(file, 4)? == ARM64 && u32_at(file, 12)? == EXECUTABLE;
        if !is_known {
            return Err(Error::NotAnExecutable);
        }
        let mut commands = Vec::new();
        let mut segments = Vec::new();
        let end = HEADER_BYTES + u32_at(file, 20)? as usize;
        let mut at = HEADER_BYTES;
        for _ in 0..u32_at(file, 16)? {
            let (kind, size) = (u32_at(file, at)?, u32_at(file, at + 4)? as usize);
            if size < 8 || at + size > end || end > file.len() {
                return Err(Error::NotAnExecutable);
            }
            if kind == command::SEGMENT {
                segments.push(Self::read_segment(file, at, size)?);
            }
            commands.push((kind, at..at + size));
            at += size;
        }
        let text = segments.iter().find(|segment| *segment.name == *TEXT);
        let base = text.filter(|text| text.offset == 0).ok_or(Error::Missing("segment __TEXT"))?.address;
        let mut image = Self {
            data: file.to_vec(),
            commands,
            segments,
            chains: Chains::default(),
            base,
        };
        image.validate()?;
        let at = image.linkedit_of(command::CHAINS)?.ok_or(Error::Missing("chained fixups"))?;
        image.chains = Chains::read(&file[at], &mut image.data, &image.segments, base)?;
        Ok(image)
    }

    fn read_segment(file: &[u8], at: usize, size: usize) -> Result<Segment, Error> {
        if size < SEGMENT_BYTES {
            return Err(Error::NotAnExecutable);
        }
        let mut segment = Segment {
            name: name_at(file, at + 8)?.into(),
            at,
            address: u64_at(file, at + 24)?,
            memory_size: u64_at(file, at + 32)?,
            offset: u64_at(file, at + 40)?,
            file_size: u64_at(file, at + 48)?,
            sections: Vec::new(),
        };
        let count = u32_at(file, at + 64)? as usize;
        if count > (size - SEGMENT_BYTES) / SECTION_BYTES {
            return Err(Error::NotAnExecutable);
        }
        for index in 0..count {
            let at = at + SEGMENT_BYTES + index * SECTION_BYTES;
            let kind = u32_at(file, at + 64)? & 0xFF;
            segment.sections.push(Section {
                name: [&*segment.name, b",", name_at(file, at)?].concat().into(),
                at,
                address: u64_at(file, at + 32)?,
                size: u64_at(file, at + 40)?,
                offset: u32_at(file, at + 48)?.into(),
                alignment: 1_u64
                    .checked_shl(u32_at(file, at + 52)?)
                    .filter(|&alignment| alignment <= ALIGNMENT_LIMIT)
                    .ok_or(Error::Damaged("a section has no possible alignment"))?,
                has_bytes: !matches!(kind, 0x1 | 0xC | 0x12),
            });
        }
        Ok(segment)
    }

    fn validate(&self) -> Result<(), Error> {
        let length = self.data.len() as u64;
        let mut end = 0;
        for segment in &self.segments {
            if !is_within(segment.address, segment.memory_size, ADDRESS_LIMIT)
                || !is_within(segment.offset, segment.file_size, length)
                || segment.file_size > segment.memory_size
                || segment.address < end
            {
                return Err(Error::Damaged("a segment has no possible place"));
            }
            end = segment.address + segment.memory_size;
            let mut before = segment.address;
            for section in &segment.sections {
                let is_placed = section.address >= before
                    && is_within(section.address, section.size, end)
                    && (!section.has_bytes
                        || section.size == 0
                        || section.offset.checked_sub(segment.offset) == Some(section.address - segment.address)
                            && is_within(section.address - segment.address, section.size, segment.file_size));
                if !is_placed {
                    return Err(Error::Damaged("a section has no possible place"));
                }
                before = section.address + section.size;
            }
        }
        if self.segments.last().is_none_or(|segment| *segment.name != *LINKEDIT) {
            return Err(Error::Damaged("the segments do not follow each other"));
        }
        Ok(())
    }

    fn command(&self, wanted: u32) -> Option<Range<usize>> {
        let mut found = self.commands.iter().filter(|(kind, _)| *kind == wanted);
        found.next().map(|(_, at)| at.clone())
    }

    fn range_at(&self, offset_at: usize, bytes: u64) -> Result<Range<usize>, Error> {
        let start = u64::from(u32_at(&self.data, offset_at)?);
        if !is_within(start, bytes, self.data.len() as u64) {
            return Err(Error::Damaged("a table of the linker is not inside the file"));
        }
        Ok(usize_of(start)?..usize_of(start + bytes)?)
    }

    /// Where the file has what a command of the linker's own tables names.
    fn linkedit_of(&self, kind: u32) -> Result<Option<Range<usize>>, Error> {
        let Some(at) = self.command(kind) else {
            return Ok(None);
        };
        let size = u32_at(&self.data, at.start + 12)?.into();
        self.range_at(at.start + 8, size).map(Some)
    }

    fn sections(&self) -> impl Iterator<Item = &Section> {
        self.segments.iter().flat_map(|segment| &segment.sections)
    }
}

impl Runtime for MachO {
    fn is_arm64(&self) -> bool {
        true
    }

    fn data(&self) -> &[u8] {
        &self.data
    }

    fn offset_of(&self, address: u64) -> Option<usize> {
        let segment = self.segments.iter().find(|segment| segment.contains(address))?;
        let inside = address - segment.address;
        (inside < segment.file_size).then(|| usize::try_from(segment.offset + inside).ok())?
    }

    fn keeps_all_at(&self, address: u64) -> bool {
        let mut sections = self.sections().filter(|section| section.size > 0);
        sections
            .find(|section| address >= section.address && address - section.address < section.size)
            .is_some_and(|section| !PACKED.contains(&&*section.name))
    }
}

/// The places that the dynamic linker writes to.
#[derive(Default, Debug, Clone, PartialEq, Eq)]
struct Chains {
    /// Those with an address of the executable.
    pointers: Vec<u64>,
    /// Those with an address of a library, and the entry without its link: which name of `names` it is.
    imports: Vec<(u64, u64)>,
    /// The kind of the entries: 2 has addresses, 6 has distances from the header.
    format: u16,
    /// The entries for names, and the names, as they stand in the file, without the padding behind the last one.
    imported: Vec<u8>,
    names: Vec<u8>,
    count: u32,
}

const CHAINS_HEADER_BYTES: usize = 32;
const STARTS_BYTES: usize = 22;
const NO_CHAIN: u16 = 0xFFFF;
const IS_IMPORT: u64 = 1 << 63;
const LINK_SHIFT: u32 = 51;
const LINK_MASK: u64 = 0xFFF << LINK_SHIFT;
const POINTER_MASK: u64 = (1 << 36) - 1;
const LINK_UNIT: u64 = 4;

impl Chains {
    /// Follows every chain of `table`, and writes into `data` the address in the place of each link, or zero for a name.
    fn read(table: &[u8], data: &mut [u8], segments: &[Segment], base: u64) -> Result<Self, Error> {
        let unknown = Error::Damaged("the chained fixups have an unknown form");
        let word = |at| u32_at(table, at).map(|value| value as usize);
        let (starts, imports, symbols) = (word(4)?, word(8)?, word(12)?);
        let (count, imports_format, packed) = (u32_at(table, 16)?, u32_at(table, 20)?, u32_at(table, 24)?);
        let import_bytes = count as usize * 4;
        if u32_at(table, 0)? != 0 || imports_format != 1 || packed != 0 || symbols < imports || symbols - imports < import_bytes {
            return Err(unknown);
        }
        let mut chains = Self {
            imported: table.get(imports..imports + import_bytes).ok_or(Error::NotAnExecutable)?.to_vec(),
            names: table.get(symbols..).ok_or(Error::NotAnExecutable)?.to_vec(),
            count,
            ..Self::default()
        };
        while chains.names.ends_with(&[0, 0]) {
            chains.names.pop();
        }
        let segment_count = word(starts)?;
        if segment_count > segments.len() {
            return Err(unknown);
        }
        for (index, segment) in segments[..segment_count].iter().enumerate() {
            let offset = word(starts + 4 + index * 4)?;
            if offset == 0 {
                continue;
            }
            let at = starts + offset;
            let format = u16_at(table, at + 6)?;
            let is_known = matches!(format, 2 | 6)
                && u64::from(u16_at(table, at + 4)?) == PAGE
                && u64_at(table, at + 8)? == segment.address - base
                && (chains.format == 0 || chains.format == format);
            if !is_known {
                return Err(unknown);
            }
            chains.format = format;
            for page in 0..u64::from(u16_at(table, at + 20)?) {
                let first = u16_at(table, at + STARTS_BYTES + page as usize * 2)?;
                if first == NO_CHAIN {
                    continue;
                }
                let mut inside = page * PAGE + u64::from(first);
                let end = segment.file_size.min((page + 1) * PAGE);
                loop {
                    if !is_within(inside, 8, end) {
                        return Err(unknown);
                    }
                    let place = usize_of(segment.offset + inside)?;
                    let entry = u64_at(data, place)?;
                    let address = segment.address + inside;
                    let mut value = 0;
                    if entry & IS_IMPORT != 0 {
                        chains.imports.push((address, entry & !LINK_MASK));
                    } else {
                        if entry & !LINK_MASK & !POINTER_MASK != 0 {
                            return Err(unknown);
                        }
                        value = (entry & POINTER_MASK) + if format == 6 { base } else { 0 };
                        chains.pointers.push(address);
                    }
                    put(data, place, value.to_le_bytes());
                    match (entry & LINK_MASK) >> LINK_SHIFT {
                        0 => break,
                        link => inside += link * LINK_UNIT,
                    }
                }
            }
        }
        chains.pointers.sort_numbers();
        chains.imports.sort_numbers();
        Ok(chains)
    }

    /// Links the places in `file` page by page, and gives the table for them. `segments` has the address of each segment and
    /// where it stands in the file.
    fn write(&self, file: &mut [u8], segments: &[NewSegment], base: u64) -> Result<Vec<u8>, Error> {
        let mut places: Vec<(u64, Option<u64>)> = self.pointers.iter().map(|&place| (place, None)).collect();
        places.extend(self.imports.iter().map(|&(place, entry)| (place, Some(entry))));
        places.shared_sort_unstable();
        let mut starts = Vec::new();
        let mut offsets = vec![0_u32; segments.len()];
        for (segment, offset) in segments.iter().zip(&mut offsets) {
            let end = segment.address + segment.file_size;
            let first = places.partition_point(|&(place, _)| place < segment.address);
            let last = places.partition_point(|&(place, _)| place < end);
            let own = &places[first..last];
            let Some(&(highest, _)) = own.last() else {
                continue;
            };
            let page_of = |place: u64| (place - segment.address) / PAGE;
            let mut pages = vec![NO_CHAIN; page_of(highest) as usize + 1];
            for (index, &(place, import)) in own.iter().enumerate() {
                let page = page_of(place);
                let start = &mut pages[page as usize];
                if *start == NO_CHAIN {
                    *start = ((place - segment.address) % PAGE) as u16;
                }
                let at = usize_of(segment.offset + (place - segment.address))?;
                let entry = match import {
                    Some(entry) => entry,
                    None => {
                        let address = u64_at(file, at)?;
                        let value = if self.format == 6 { address.wrapping_sub(base) } else { address };
                        if value & !POINTER_MASK != 0 {
                            return Err(Error::OutOfReach(place));
                        }
                        value
                    }
                };
                let next = own.get(index + 1).filter(|&&(next, _)| page_of(next) == page);
                let distance = next.map_or(0, |&(next, _)| next - place);
                if distance % LINK_UNIT != 0 || next.is_some() && distance < 8 {
                    return Err(Error::OutOfReach(place));
                }
                put(file, at, (entry | (distance / LINK_UNIT) << LINK_SHIFT).to_le_bytes());
            }
            let table = 4 + segments.len() * 4;
            *offset = (align_up(table as u64, 8) as usize + starts.len()) as u32;
            let size = STARTS_BYTES + pages.len() * 2;
            starts.extend_from_slice(&(size as u32).to_le_bytes());
            starts.extend_from_slice(&(PAGE as u16).to_le_bytes());
            starts.extend_from_slice(&self.format.to_le_bytes());
            starts.extend_from_slice(&(segment.address - base).to_le_bytes());
            starts.extend_from_slice(&0_u32.to_le_bytes());
            starts.extend_from_slice(&(pages.len() as u16).to_le_bytes());
            starts.extend(pages.iter().flat_map(|page| page.to_le_bytes()));
            starts.resize(starts.len().next_multiple_of(8), 0);
        }
        let mut table = vec![0; CHAINS_HEADER_BYTES];
        table.extend_from_slice(&(segments.len() as u32).to_le_bytes());
        table.extend(offsets.iter().flat_map(|offset| offset.to_le_bytes()));
        table.resize(table.len().next_multiple_of(8), 0);
        table.extend_from_slice(&starts);
        let imports = table.len() as u32;
        table.extend_from_slice(&self.imported);
        let symbols = table.len() as u32;
        table.extend_from_slice(&self.names);
        for (at, value) in [
            (4, CHAINS_HEADER_BYTES as u32),
            (8, imports),
            (12, symbols),
            (16, self.count),
            (20, 1),
        ] {
            put(&mut table, at, value.to_le_bytes());
        }
        Ok(table)
    }
}

#[derive(Debug, Clone, Default)]
struct NewSegment {
    address: u64,
    memory_size: u64,
    offset: u64,
    file_size: u64,
    /// The address and the size of each of its sections.
    sections: Vec<(u64, u64)>,
}

struct Layout<'c> {
    placement: Placement<'c>,
    segments: Vec<NewSegment>,
}

/// The runtime with its sections in `order`, or the part of it that `choice` names.
pub(crate) fn write(
    runtime: &[u8],
    tables: &Tables,
    choice: Option<Choice<'_>>,
    order: Order,
) -> Result<Vec<u8>, Error> {
    let image = MachO::read(runtime)?;
    let layout = Layout::plan(&image, tables, choice, order)?;
    let mut file = layout.copy(&image, tables)?;
    let offset_of = |address| layout.offset_of(address);
    layout.placement.write_references(&image, tables, &mut file, offset_of)?;
    layout.placement.write_builtins(tables, &mut file, offset_of)?;
    let chains = layout.new_chains(&image, tables, &file)?;
    layout.write_headers(&image, tables, &chains, &mut file)?;
    layout.check(&image, tables, &chains, &file)?;
    Ok(file)
}

impl<'c> Layout<'c> {
    fn plan(image: &MachO, tables: &Tables, choice: Option<Choice<'c>>, order: Order) -> Result<Self, Error> {
        let mut placement = Placement::new(tables, choice);
        placement.check_data(image, tables)?;
        let wanted = placement.wanted_stubs(image, tables);
        let stubs = placement.collect_data(tables, &wanted);
        let has_place = |name: &[u8]| image.sections().any(|section| *section.name == *name);
        if !has_place(CODE) || !has_place(CONSTANTS) {
            return Err(Error::Missing("section for code or for constants"));
        }
        let mut segments = Vec::new();
        let mut covered = 0;
        let mut end = 0;
        let mut offset = 0;
        for segment in &image.segments {
            if *segment.name == *NO_PAGES || *segment.name == *LINKEDIT {
                let address = if *segment.name == *LINKEDIT { end } else { segment.address };
                segments.push(NewSegment {
                    address,
                    memory_size: segment.memory_size,
                    offset,
                    ..NewSegment::default()
                });
                end = address + segment.memory_size;
                continue;
            }
            let mut new = NewSegment {
                address: end,
                offset,
                ..NewSegment::default()
            };
            if *segment.name == *TEXT && end != segment.address {
                return Err(Error::Damaged("something lies in front of the code"));
            }
            let is_packed = segment.sections.iter().any(|section| PACKED.contains(&&*section.name));
            let front = segment.sections.first().map_or(0, |first| first.address - segment.address);
            let mut next = new.address + front;
            let mut bytes_end = new.address;
            for section in &segment.sections {
                let parts = tables.range_in(section.address..section.address + section.size);
                let start = if is_packed {
                    align_up(next, section.alignment)
                } else {
                    new.address + (section.address - segment.address)
                };
                next = start;
                covered += parts.len();
                if PACKED.contains(&&*section.name) {
                    let mut parts: Vec<usize> = parts.filter(|&part| placement.stays(part)).collect();
                    if let Order::Shuffled(seed) = order {
                        shuffle(&mut parts, seed);
                    }
                    for part in parts {
                        next = align_up(next, tables.sections[part].alignment);
                        placement.addresses[part] = next;
                        next += tables.sections[part].size;
                    }
                    if *section.name == *CODE {
                        placement.stub_start = align_up(next, ADDED_ALIGNMENT);
                        next = placement.stub_start + (stubs.len() * stub_bytes(true)) as u64;
                    }
                    if *section.name == *CONSTANTS {
                        placement.data_start = align_up(next, ADDED_ALIGNMENT);
                        next = placement.data_start + placement.data.len() as u64;
                    }
                } else if choice.is_none() || *section.name != *TRIM_TABLE {
                    for part in parts {
                        placement.addresses[part] = start + (tables.sections[part].address - section.address);
                    }
                    next += section.size;
                }
                new.sections.push((start, next - start));
                if section.has_bytes && next > start {
                    bytes_end = next;
                }
            }
            new.memory_size = align_up(next.max(new.address + 1), PAGE) - new.address;
            new.file_size = align_up(bytes_end, PAGE) - new.address;
            if !is_packed {
                new.memory_size = align_up(segment.memory_size, PAGE);
                new.file_size = segment.file_size;
                if !new.file_size.is_multiple_of(PAGE) {
                    return Err(Error::Damaged("a segment does not end with a page"));
                }
            }
            end = new.address + new.memory_size;
            offset += new.file_size;
            segments.push(new);
        }
        if covered != tables.sections.len() {
            return Err(Error::MalformedTables);
        }
        placement.write_stubs(true, &stubs)?;
        Ok(Self { placement, segments })
    }

    /// Where the byte at the new `address` stands in the new file.
    fn offset_of(&self, address: u64) -> usize {
        let mut segments = self.segments.iter().filter(|segment| segment.file_size > 0);
        let segment = segments.find(|segment| address >= segment.address && address - segment.address < segment.file_size);
        segment.map_or(usize::MAX, |segment| (segment.offset + (address - segment.address)) as usize)
    }

    /// The sections of the old file with their new addresses and sizes.
    fn sections<'i>(&'i self, image: &'i MachO) -> impl Iterator<Item = (&'i Section, (u64, u64))> {
        let new = self.segments.iter().flat_map(|segment| segment.sections.iter().copied());
        image.sections().zip(new)
    }

    fn copy(&self, image: &MachO, tables: &Tables) -> Result<Vec<u8>, Error> {
        let size = self.segments.last().map_or(0, |segment| segment.offset);
        let mut file = Vec::new();
        let limit = 2 * image.data.len() as u64 + (64 << 20);
        if size > limit || file.try_reserve_exact(size as usize).is_err() {
            return Err(Error::TooLarge(size));
        }
        file.resize(size as usize, 0);
        let mut copy = |from: usize, to: usize, size: u64| -> Result<(), Error> {
            let size = usize_of(size)?;
            let bytes = image.data.get(from..from.saturating_add(size)).ok_or(Error::NotAnExecutable)?;
            let room = file.get_mut(to..to.saturating_add(size)).ok_or(Error::NotAnExecutable)?;
            room.copy_from_slice(bytes);
            Ok(())
        };
        copy(0, 0, HEADER_BYTES as u64)?;
        for (section, (address, size)) in self.sections(image) {
            if !section.has_bytes || size == 0 {
                continue;
            }
            if !PACKED.contains(&&*section.name) {
                copy(usize_of(section.offset)?, self.offset_of(address), section.size)?;
                continue;
            }
            for part in tables.range_in(section.address..section.address + section.size) {
                let old = &tables.sections[part];
                if self.placement.stays(part) {
                    let from = section.offset + (old.address - section.address);
                    copy(usize_of(from)?, self.offset_of(self.placement.addresses[part]), old.size)?;
                }
            }
        }
        for (bytes, start) in [
            (&self.placement.data, self.placement.data_start),
            (&self.placement.stub_code, self.placement.stub_start),
        ] {
            if !bytes.is_empty() {
                let at = self.offset_of(start);
                file[at..at + bytes.len()].copy_from_slice(bytes);
            }
        }
        Ok(file)
    }

    /// The new address of what stood at `address`. `None` if it is left out.
    fn moved(&self, image: &MachO, tables: &Tables, address: u64) -> Option<u64> {
        if address < image.base + PAGE && image.sections().all(|section| address < section.address) {
            return Some(address);
        }
        if let Some(part) = tables.section_at(address) {
            let is_there = self.placement.stays(part) || image.keeps_all_at(address);
            let inside = address - tables.sections[part].address;
            return is_there.then(|| self.placement.addresses[part] + inside);
        }
        let (section, (new, _)) = self.sections(image).find(|(section, _)| {
            address >= section.address && address - section.address < section.size.max(1)
        })?;
        (!PACKED.contains(&&*section.name)).then(|| new + (address - section.address))
    }

    /// The places that the dynamic linker writes to in the new file: those of the old one that are still there and not
    /// empty, and the new texts of built-in modules.
    fn new_chains(&self, image: &MachO, tables: &Tables, file: &[u8]) -> Result<Chains, Error> {
        let mut pointers = BTreeSet::new();
        let old = image.chains.pointers.iter().filter_map(|&place| self.moved(image, tables, place));
        for place in old.chain(self.placement.places_of_texts(tables)) {
            if u64_at(file, self.offset_of(place))? != 0 {
                pointers.insert(place);
            }
        }
        let imports = image.chains.imports.iter();
        let imports = imports.filter_map(|&(place, entry)| Some((self.moved(image, tables, place)?, entry)));
        let mut imports: Vec<_> = imports.collect();
        imports.sort_numbers();
        Ok(Chains {
            pointers: pointers.into_iter().collect(),
            imports,
            ..image.chains.clone()
        })
    }

    /// The names that native add-ons ask for, with the new addresses of what is still there.
    fn new_exports(&self, image: &MachO, tables: &Tables) -> Result<Vec<Export>, Error> {
        let Some(at) = image.linkedit_of(command::EXPORTS)? else {
            return Ok(Vec::new());
        };
        let old = read_exports(&image.data[at])?;
        Ok(old
            .into_iter()
            .filter_map(|mut export| {
                if export.has_address() {
                    export.address = self.moved(image, tables, image.base + export.address)? - image.base;
                }
                Some(export)
            })
            .collect())
    }

    /// Writes the load commands, and behind the segments the tables of the linker: chains, exports, symbols and room for a
    /// signature. Each of them ends where the next one starts, with its padding inside of it: Apple's tools sign no file
    /// again that has bytes in `__LINKEDIT` which belong to nothing.
    fn write_headers(
        &self,
        image: &MachO,
        tables: &Tables,
        chains: &Chains,
        file: &mut Vec<u8>,
    ) -> Result<(), Error> {
        let old = &image.data;
        let linkedit = self.segments.last().map_or(0, |segment| segment.offset);
        let mut tail = chains.write(file, &self.segments, image.base)?;
        tail.resize(tail.len().next_multiple_of(8), 0);
        let chains_bytes = tail.len();
        let exports_at = tail.len();
        tail.extend_from_slice(&write_exports(&self.new_exports(image, tables)?));
        tail.resize(tail.len().next_multiple_of(8), 0);
        let exports_bytes = tail.len() - exports_at;
        let symbols = self.new_symbols(image, tables, &mut tail)?;
        let signature_at = tail.len();
        tail.resize(signature_at + EMPTY_SIGNATURE_BYTES, 0);

        let mut commands = Vec::new();
        let mut count = 0_u32;
        let place = |at: usize| -> Result<[u8; 4], Error> {
            u32::try_from(linkedit + at as u64)
                .map(u32::to_le_bytes)
                .map_err(|_| Error::TooLarge(linkedit))
        };
        let mut index = 0;
        for (kind, at) in &image.commands {
            if command::DROPPED.contains(kind) {
                continue;
            }
            let start = commands.len();
            commands.extend_from_slice(&old[at.clone()]);
            count += 1;
            let new = &mut commands[start..];
            let mut give = |at: usize, bytes: usize| -> Result<(), Error> {
                put(new, 8, place(at)?);
                put(new, 12, (bytes as u32).to_le_bytes());
                Ok(())
            };
            match *kind {
                command::SEGMENT => {
                    self.write_segment(image, index, tail.len(), new)?;
                    index += 1;
                }
                command::CHAINS => give(0, chains_bytes)?,
                command::EXPORTS => give(exports_at, exports_bytes)?,
                command::SIGNATURE => give(signature_at, tail.len() - signature_at)?,
                command::SYMBOLS => {
                    put(new, 8, place(symbols.entries_at)?);
                    put(new, 12, symbols.count.to_le_bytes());
                    put(new, 16, place(symbols.names_at)?);
                    put(new, 20, symbols.names_bytes.to_le_bytes());
                }
                command::DYNAMIC_SYMBOLS => {
                    for (at, value) in (8..32).step_by(4).zip(symbols.groups) {
                        put(new, at, value.to_le_bytes());
                    }
                    if u32_at(new, 60)? != 0 {
                        put(new, 56, place(symbols.indirect_at)?);
                    }
                }
                command::MAIN => {
                    let entry = image.base + u64_at(new, 8)?;
                    let entry = self.moved(image, tables, entry).ok_or(Error::UnknownAddress(entry))?;
                    put(new, 8, (entry - image.base).to_le_bytes());
                }
                kind if command::UNCHANGED.contains(&kind) => {}
                _ => return Err(Error::Damaged("a load command is not known")),
            }
        }
        let room = image.sections().map(|section| section.address - image.base).min().unwrap_or(0);
        if (HEADER_BYTES + commands.len()) as u64 > room {
            return Err(Error::NoRoom((HEADER_BYTES + commands.len()) as u64 - room));
        }
        put(file, 16, count.to_le_bytes());
        put(file, 20, (commands.len() as u32).to_le_bytes());
        file[HEADER_BYTES..HEADER_BYTES + commands.len()].copy_from_slice(&commands);
        file.extend_from_slice(&tail);
        Ok(())
    }

    fn write_segment(&self, image: &MachO, index: usize, tail: usize, new: &mut [u8]) -> Result<(), Error> {
        let (old, segment) = (&image.segments[index], &self.segments[index]);
        let is_last = *old.name == *LINKEDIT;
        let file_size = if is_last { tail as u64 } else { segment.file_size };
        let memory_size = if is_last { align_up(file_size, PAGE) } else { segment.memory_size };
        for (at, value) in [
            (24, segment.address),
            (32, memory_size),
            (40, if file_size == 0 { old.offset.min(segment.offset) } else { segment.offset }),
            (48, file_size),
        ] {
            put(new, at, value.to_le_bytes());
        }
        for (section, &(address, size)) in old.sections.iter().zip(&segment.sections) {
            let at = section.at - old.at;
            put(new, at + 32, address.to_le_bytes());
            put(new, at + 40, size.to_le_bytes());
            let offset = if section.has_bytes { segment.offset + (address - segment.address) } else { 0 };
            let offset = u32::try_from(offset).map_err(|_| Error::TooLarge(offset))?;
            put(new, at + 48, offset.to_le_bytes());
        }
        Ok(())
    }

    /// Adds the symbols that are still there to `tail`, the numbers of those that stubs and tables of addresses are for, and
    /// their names.
    fn new_symbols(&self, image: &MachO, tables: &Tables, tail: &mut Vec<u8>) -> Result<NewSymbols, Error> {
        let data = &image.data;
        let at = image.command(command::SYMBOLS).ok_or(Error::Missing("table of symbols"))?.start;
        let dynamic = image.command(command::DYNAMIC_SYMBOLS).ok_or(Error::Missing("table of symbols"))?.start;
        let count = u32_at(data, at + 12)?;
        let entries = image.range_at(at + 8, u64::from(count) * SYMBOL_BYTES as u64)?;
        let names = image.range_at(at + 16, u32_at(data, at + 20)?.into())?;
        let mut numbers = vec![None; count as usize];
        let mut new_names = vec![b' ', 0];
        let mut new = NewSymbols {
            entries_at: tail.len(),
            ..NewSymbols::default()
        };
        let groups: Vec<u32> = (0..6)
            .map(|field| u32_at(data, dynamic + 8 + field * 4))
            .collect::<Result<_, _>>()?;
        for (index, entry) in data[entries].chunks_exact(SYMBOL_BYTES).enumerate() {
            let mut entry = entry.to_vec();
            if entry[4] & 0xE0 == 0 && entry[4] & 0x0E == 0x0E {
                let Some(address) = self.moved(image, tables, u64_at(&entry, 8)?) else {
                    continue;
                };
                put(&mut entry, 8, address.to_le_bytes());
            }
            let name = data[names.clone()].get(u32_at(&entry, 0)? as usize..).ok_or(Error::NotAnExecutable)?;
            let end = strings::index_of_char_usize(name, 0).ok_or(Error::NotAnExecutable)?;
            put(&mut entry, 0, (new_names.len() as u32).to_le_bytes());
            new_names.extend_from_slice(&name[..=end]);
            tail.extend_from_slice(&entry);
            numbers[index] = Some(new.count);
            new.count += 1;
            for group in 0..3 {
                let (start, size) = (groups[group * 2], groups[group * 2 + 1]);
                let is_inside = (index as u32).checked_sub(start).is_some_and(|inside| inside < size);
                new.groups[group * 2 + 1] += u32::from(is_inside);
            }
        }
        new.groups[2] = new.groups[1];
        new.groups[4] = new.groups[2] + new.groups[3];
        if new.groups[4] + new.groups[5] != new.count {
            return Err(Error::Damaged("the symbols are not in their three groups"));
        }
        let indirect = image.range_at(dynamic + 56, u64::from(u32_at(data, dynamic + 60)?) * 4)?;
        new.indirect_at = tail.len();
        for entry in data[indirect].chunks_exact(4) {
            const NO_NAME: u32 = 0x8000_0000;
            let old = u32_at(entry, 0)?;
            let number = match old & 0xC000_0000 {
                0 => numbers.get(old as usize).copied().flatten().unwrap_or(NO_NAME),
                _ => old,
            };
            tail.extend_from_slice(&number.to_le_bytes());
        }
        new.names_at = tail.len();
        tail.extend_from_slice(&new_names);
        tail.resize(tail.len().next_multiple_of(SIGNATURE_ALIGNMENT), 0);
        new.names_bytes = (tail.len() - new.names_at) as u32;
        Ok(new)
    }

    /// Reads `file` as the kernel and the dynamic linker would, and compares where everything leads.
    fn check(&self, image: &MachO, tables: &Tables, chains: &Chains, file: &[u8]) -> Result<(), Error> {
        let result = MachO::read(file)?;
        if result.chains != *chains {
            return Err(Error::Damaged("the new chains do not lead to the places of the pointers"));
        }
        for section in result.sections() {
            if section.address % section.alignment != 0 {
                return Err(Error::Damaged("a section of the new file is not aligned"));
            }
        }
        for (old, new) in image.segments.iter().zip(&result.segments) {
            if new.offset % PAGE != 0 || new.address % PAGE != 0 || old.name != new.name {
                return Err(Error::Damaged("a segment of the new file does not start with a page"));
            }
        }
        let exports = result.linkedit_of(command::EXPORTS)?.map(|at| read_exports(&result.data[at]));
        if exports.transpose()?.unwrap_or_default() != self.new_exports(image, tables)? {
            return Err(Error::Damaged("the names in the new file are not those of the old one"));
        }
        self.placement.check(image, tables, &result)?;
        let is_kept = |section: &[u8]| self.placement.choice.is_none() || *section != *TRIM_TABLE;
        self.placement.check_bytes(image, tables, &result, is_kept)
    }
}

/// Where the tables of symbols stand in the tail of the new file.
#[derive(Default)]
struct NewSymbols {
    entries_at: usize,
    count: u32,
    /// Start and size of the local, the exported and the imported symbols.
    groups: [u32; 6],
    indirect_at: usize,
    names_at: usize,
    names_bytes: u32,
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::arm64;
    use crate::compact::{compact, cut};
    use crate::rules::{Rules, Stubs, flag};
    use crate::{Reference, ReferenceKind};

    const BASE: u64 = 0x1_0000_0000;
    const FIRST: u64 = BASE + 0x1000;
    const SECOND: u64 = FIRST + 0x20;
    const STUB: u64 = FIRST + 0x40;
    const TEXTS: u64 = FIRST + 0x60;
    const TABLE: u64 = BASE + PAGE;
    const POINTERS: u64 = TABLE + 0x10;
    const DATA: u64 = BASE + 2 * PAGE;
    const LAST: u64 = BASE + 3 * PAGE;

    fn put_word(file: &mut [u8], kind: ReferenceKind, word: u32, place: u64, address: u64) {
        let word = arm64::write(kind, word, place, address).unwrap();
        put(file, (place - BASE) as usize, word.to_le_bytes());
    }

    fn segment(name: &str, address: u64, size: u64, sections: &[(&str, u64, u64, u32)]) -> Vec<u8> {
        let mut bytes = vec![0; SEGMENT_BYTES + sections.len() * SECTION_BYTES];
        let is_empty = address < BASE;
        let values = [address, size, if is_empty { 0 } else { address - BASE }, if is_empty { 0 } else { size }];
        put(&mut bytes, 0, command::SEGMENT.to_le_bytes());
        bytes[8..8 + name.len()].copy_from_slice(name.as_bytes());
        for (at, value) in (24..).step_by(8).zip(values) {
            put(&mut bytes, at, value.to_le_bytes());
        }
        put(&mut bytes, 64, (sections.len() as u32).to_le_bytes());
        for (index, &(section, address, size, alignment)) in sections.iter().enumerate() {
            let at = SEGMENT_BYTES + index * SECTION_BYTES;
            bytes[at..at + section.len()].copy_from_slice(section.as_bytes());
            bytes[at + 16..at + 16 + name.len()].copy_from_slice(name.as_bytes());
            put(&mut bytes, at + 32, address.to_le_bytes());
            put(&mut bytes, at + 40, size.to_le_bytes());
            put(&mut bytes, at + 48, ((address - BASE) as u32).to_le_bytes());
            put(&mut bytes, at + 52, alignment.to_le_bytes());
        }
        bytes
    }

    fn command_of(kind: u32, words: &[u32]) -> Vec<u8> {
        let words = [kind, 0].into_iter().chain(words.iter().copied()).flat_map(|word| word.to_le_bytes());
        words.collect()
    }

    /// The first function, where the program starts, takes the address of a text and of a pointer, and calls the second one
    /// and a function of a library. The pointers lead to the second function and to the text, the data to the pointers. The
    /// second function has a name that a library can ask for.
    fn runtime() -> (Vec<u8>, Tables) {
        let mut file = vec![0; 3 * PAGE as usize];
        put_word(&mut file, ReferenceKind::Page21, 0x9000_0000, FIRST, TEXTS + 0x12);
        put_word(&mut file, ReferenceKind::Offset12, 0x9100_0000, FIRST + 4, TEXTS + 0x12);
        put_word(&mut file, ReferenceKind::Page21, 0x9000_0001, FIRST + 8, POINTERS);
        put_word(&mut file, ReferenceKind::Offset12, 0xF940_0021, FIRST + 12, POINTERS);
        put_word(&mut file, ReferenceKind::Branch26, 0x9400_0000, FIRST + 16, SECOND);
        put_word(&mut file, ReferenceKind::Branch26, 0x9400_0000, FIRST + 20, STUB);
        put_word(&mut file, ReferenceKind::Page21, 0x9000_0010, STUB, TABLE + 8);
        put_word(&mut file, ReferenceKind::Offset12, 0xF940_0210, STUB + 4, TABLE + 8);
        file[(TEXTS - BASE) as usize..][..0x20].copy_from_slice(b"a text of 16 byte\0another text\0\0");
        for (place, address) in [(TABLE, SECOND), (POINTERS, SECOND), (POINTERS + 8, TEXTS + 0x12), (DATA, POINTERS + 8)] {
            put(&mut file, (place - BASE) as usize, address.to_le_bytes());
        }
        let chains = Chains {
            pointers: vec![TABLE, POINTERS, POINTERS + 8, DATA],
            imports: vec![(TABLE + 8, IS_IMPORT)],
            format: 6,
            imported: vec![1, 2, 0, 0],
            names: b"\0_puts\0".to_vec(),
            count: 1,
        };
        let places: Vec<NewSegment> = [(0, 0), (BASE, PAGE), (TABLE, PAGE), (DATA, PAGE), (LAST, 0)]
            .map(|(address, file_size)| NewSegment {
                address,
                offset: address.saturating_sub(BASE),
                file_size,
                ..NewSegment::default()
            })
            .into();
        let mut tail = chains.write(&mut file, &places, BASE).unwrap();
        let chains_bytes = tail.len() as u32;
        tail.resize(tail.len().next_multiple_of(8), 0);
        let at = |tail: &Vec<u8>| (LAST - BASE) as u32 + tail.len() as u32;
        let exports_at = at(&tail);
        let exports = vec![Export::new(b"_second", SECOND - BASE)];
        tail.extend_from_slice(&write_exports(&exports));
        let exports_bytes = at(&tail) - exports_at;
        tail.resize(tail.len().next_multiple_of(8), 0);
        let symbols_at = at(&tail);
        for (name, kind, section, address) in [(2_u32, 0xF_u8, 1_u8, FIRST), (9, 0xF, 1, SECOND), (17, 1, 0, 0)] {
            tail.extend_from_slice(&name.to_le_bytes());
            tail.extend_from_slice(&[kind, section, 0, 0]);
            tail.extend_from_slice(&address.to_le_bytes());
        }
        let indirect_at = at(&tail);
        tail.extend([2_u32, 1, 2].iter().flat_map(|number| number.to_le_bytes()));
        let names_at = at(&tail);
        tail.extend_from_slice(b" \0_first\0_second\0_puts\0");
        let names_bytes = at(&tail) - names_at;
        tail.resize(tail.len().next_multiple_of(16), 0);
        let signature_at = at(&tail);
        tail.extend_from_slice(&[0xFA; 0x40]);

        let mut main = command_of(command::MAIN, &[(FIRST - BASE) as u32, 0, 0, 0]);
        main.truncate(24);
        let commands = [
            segment("__PAGEZERO", 0, BASE, &[]),
            segment(
                "__TEXT",
                BASE,
                PAGE,
                &[
                    ("__text", FIRST, 0x40, 4),
                    ("__stubs", STUB, 12, 2),
                    ("__const", TEXTS - 8, 4, 2),
                    ("__cstring", TEXTS, 0x20, 0),
                ],
            ),
            segment("__DATA_CONST", TABLE, PAGE, &[("__got", TABLE, 0x10, 3), ("__const", POINTERS, 0x10, 3)]),
            segment("__DATA", DATA, PAGE, &[("__data", DATA, 8, 3)]),
            segment("__LINKEDIT", LAST, tail.len() as u64, &[]),
            command_of(command::CHAINS, &[(LAST - BASE) as u32, chains_bytes]),
            command_of(command::EXPORTS, &[exports_at, exports_bytes]),
            command_of(command::SYMBOLS, &[symbols_at, 3, names_at, names_bytes]),
            command_of(
                command::DYNAMIC_SYMBOLS,
                &[0, 0, 0, 2, 2, 1, 0, 0, 0, 0, 0, 0, indirect_at, 3, 0, 0, 0, 0],
            ),
            command_of(0x26, &[0, 0]),
            main,
            command_of(command::SIGNATURE, &[signature_at, 0x40]),
        ];
        let mut at = HEADER_BYTES;
        for mut command in commands.iter().cloned() {
            let size = command.len() as u32;
            put(&mut command, 4, size.to_le_bytes());
            file[at..at + command.len()].copy_from_slice(&command);
            at += command.len();
        }
        file[..4].copy_from_slice(&MAGIC);
        for (place, value) in [
            (4, ARM64),
            (12, EXECUTABLE),
            (16, commands.len() as u32),
            (20, (at - HEADER_BYTES) as u32),
        ] {
            put(&mut file, place, value.to_le_bytes());
        }
        file.extend_from_slice(&tail);

        let to = |offset, kind, target, addend| Reference {
            offset,
            kind,
            target,
            addend,
        };
        use ReferenceKind::{Absolute64, Branch26, Offset12, Page21};
        let tables = Tables::of(
            &[".text", "__TEXT,__stubs", ".rodata", ".got", "__DATA,__data"],
            &[
                (
                    FIRST,
                    0x18,
                    4,
                    0,
                    &[
                        to(0, Page21, 5, 0),
                        to(4, Offset12, 5, 0),
                        to(8, Page21, 7, 0),
                        to(12, Offset12, 7, 0),
                        to(16, Branch26, 1, 0),
                        to(20, Branch26, 2, 0),
                    ],
                ),
                (SECOND, 0x20, 16, 0, &[]),
                (STUB, 12, 4, 1, &[to(0, Page21, 6, 8), to(4, Offset12, 6, 0)]),
                (TEXTS - 8, 4, 4, 2, &[]),
                (TEXTS, 0x12, 1, 2, &[]),
                (TEXTS + 0x12, 0xD, 1, 2, &[]),
                (TABLE, 0x10, 8, 3, &[to(0, Absolute64, 1, 0)]),
                (POINTERS, 0x10, 8, 2, &[to(0, Absolute64, 1, 0), to(8, Absolute64, 5, 0)]),
                (DATA, 8, 8, 4, &[to(0, Absolute64, 7, 0)]),
            ],
        );
        (file, tables)
    }

    fn word(image: &MachO, address: u64) -> u64 {
        u64_at(&image.data, image.offset_of(address).unwrap()).unwrap()
    }

    fn entry_of(image: &MachO) -> u64 {
        let main = image.command(command::MAIN).unwrap();
        image.base + u64_at(&image.data, main.start + 8).unwrap()
    }

    fn led_to(image: &MachO, kind: ReferenceKind, place: u64) -> u64 {
        arm64::read(kind, word(image, place) as u32, place).unwrap()
    }

    /// Where the pair of instructions at `place` leads to.
    fn address_in(image: &MachO, place: u64) -> u64 {
        led_to(image, ReferenceKind::Page21, place) + led_to(image, ReferenceKind::Offset12, place + 4)
    }

    fn exports_of(image: &MachO) -> Vec<Export> {
        let at = image.linkedit_of(command::EXPORTS).unwrap().unwrap();
        read_exports(&image.data[at]).unwrap()
    }

    #[test]
    fn every_order_leads_to_the_same_places() {
        let (file, tables) = runtime();
        let mut entries = BTreeSet::new();
        for order in [Order::AsLinked].into_iter().chain((1..9).map(Order::Shuffled)) {
            let result = compact(&file, &tables, order).unwrap();
            let image = MachO::read(&result).unwrap();
            let first = entry_of(&image);
            entries.insert(first);
            let text = address_in(&image, first);
            let at = image.offset_of(text).unwrap();
            assert_eq!(&image.data[at..at + 13], b"another text\0");
            let pointers = address_in(&image, first + 8);
            let second = led_to(&image, ReferenceKind::Branch26, first + 16);
            assert_eq!([word(&image, pointers), word(&image, pointers + 8)], [second, text]);
            let data = image.segments[3].address;
            assert_eq!(word(&image, data), pointers + 8);
            let stub = led_to(&image, ReferenceKind::Branch26, first + 20);
            let imports: Vec<u64> = image.chains.imports.iter().map(|&(place, _)| place).collect();
            assert_eq!(imports, [address_in(&image, stub)]);
            assert_eq!(exports_of(&image), [Export::new(b"_second", second - BASE)]);
            assert!(image.command(0x26).is_none());
        }
        assert!(entries.len() > 1);
    }

    fn without_second_function() -> Vec<u8> {
        let (file, tables) = runtime();
        let explicit = flag::ROOT | flag::EXPLICIT;
        let flags = [
            explicit,
            0,
            explicit,
            explicit,
            0,
            flag::ROOT,
            explicit | flag::ZEROED,
            explicit,
            flag::ROOT,
        ];
        let stubs = Stubs {
            call: 0,
            throw: 0,
            nothing: 0,
            data: 3,
        };
        let rules = Rules::of(&flags, &[(1, "Bun.second")], stubs);
        let kept = rules.keep(&tables, []);
        assert!(!kept.has_node(1) && kept.has_node(7) && kept.has_node(5) && !kept.has_node(4));
        cut(&file, &tables, &rules, &kept, &[], Order::AsLinked).unwrap()
    }

    #[test]
    fn what_is_left_out_has_no_name_and_no_link() {
        let image = MachO::read(&without_second_function()).unwrap();
        let first = entry_of(&image);
        let table = image.segments[2].address;
        let pointers = address_in(&image, first + 8);
        assert_eq!(word(&image, table), 0);
        assert!(!image.chains.pointers.contains(&table));
        let stub = word(&image, pointers);
        assert!(image.chains.pointers.contains(&pointers));
        let name = image.offset_of(address_in(&image, stub)).unwrap();
        assert_eq!(&image.data[name..name + 11], b"Bun.second\0");
        assert_eq!(led_to(&image, ReferenceKind::Branch26, stub + 8), first);
        assert_ne!(led_to(&image, ReferenceKind::Branch26, first + 16), stub);
        assert!(exports_of(&image).is_empty());
        let symbols = image.command(command::SYMBOLS).unwrap().start;
        assert_eq!(u32_at(&image.data, symbols + 12), Ok(2));
        let names = image.data.windows(8).filter(|name| name == b"_second\0");
        assert_eq!(names.count(), 0);
    }

    /// [`runtime`] with a table of addresses whose first entry leads to the constants of section 3, which nothing lets stay.
    /// The first function stays and loads that entry, and has a mark to the constants if `is_marked`.
    fn cut_with_constants_behind_the_table(is_marked: bool) -> Result<Vec<u8>, Error> {
        let (mut file, tables) = runtime();
        let constants = TEXTS - 8;
        let entry = u64_at(&file, (TABLE - BASE) as usize).unwrap();
        let entry = entry & !POINTER_MASK | (constants - BASE);
        put(&mut file, (TABLE - BASE) as usize, entry.to_le_bytes());
        put_word(&mut file, ReferenceKind::Page21, 0x9000_0000, FIRST, TABLE);
        put_word(&mut file, ReferenceKind::Offset12, 0xF940_0000, FIRST + 4, TABLE);
        let to = |offset, kind, target| Reference {
            offset,
            kind,
            target,
            addend: 0,
        };
        let sections: Vec<(u64, u64, u64, u32, Vec<Reference>)> = tables
            .sections
            .iter()
            .enumerate()
            .map(|(index, section)| {
                let mut references = tables.references_of(index).to_vec();
                if index == 0 {
                    references[0] = to(0, ReferenceKind::Page21, 6);
                    references[1] = to(4, ReferenceKind::Offset12, 6);
                    if is_marked {
                        references.insert(0, to(0, ReferenceKind::Mark, 3));
                    }
                }
                if index == 6 {
                    references[0] = to(0, ReferenceKind::Absolute64, 3);
                }
                (section.address, section.size, section.alignment, section.output, references)
            })
            .collect();
        let sections: Vec<_> = sections
            .iter()
            .map(|(address, size, alignment, output, references)| {
                (*address, *size, *alignment, *output, &references[..])
            })
            .collect();
        let tables = Tables::of(
            &[".text", "__TEXT,__stubs", ".rodata", ".got", "__DATA,__data"],
            &sections,
        );
        let explicit = flag::ROOT | flag::EXPLICIT;
        let table = explicit | flag::READS_NO_LEFT_OUT_DATA;
        let flags = [explicit, flag::ROOT, explicit, 0, flag::ROOT, flag::ROOT, table, flag::ROOT, flag::ROOT];
        let stubs = Stubs {
            call: 1,
            throw: 1,
            nothing: 1,
            data: 4,
        };
        let rules = Rules::of(&flags, &[], stubs);
        let kept = rules.keep(&tables, []);
        assert!(kept.has_node(0) && !kept.has_node(3));
        cut(&file, &tables, &rules, &kept, &[], Order::AsLinked)
    }

    #[test]
    fn constants_that_are_only_read_through_the_table_of_addresses_cannot_be_left_out() {
        assert_eq!(
            cut_with_constants_behind_the_table(true).err(),
            Some(Error::LeftOutData {
                source_address: FIRST,
                target: TEXTS - 8,
            })
        );
        let without_mark = cut_with_constants_behind_the_table(false).unwrap();
        let image = MachO::read(&without_mark).unwrap();
        let entry = word(&image, address_in(&image, entry_of(&image)));
        let at = image.offset_of(entry).unwrap();
        assert_eq!(&image.data[at..at + 17], b"a text of 16 byte");
    }

    /// Where the tables in `__LINKEDIT` begin and end, in their order.
    fn tables_in_linkedit(file: &[u8]) -> Vec<Range<usize>> {
        let of = |kind| find_command(file, |found, _| found == kind).unwrap();
        let word = |at| u32_at(file, at).unwrap() as usize;
        let mut tables: Vec<_> = [command::CHAINS, command::EXPORTS, command::SIGNATURE]
            .map(of)
            .map(|at| word(at + 8)..word(at + 8) + word(at + 12))
            .into();
        let (symbols, dynamic) = (of(command::SYMBOLS), of(command::DYNAMIC_SYMBOLS));
        tables.push(word(symbols + 8)..word(symbols + 8) + word(symbols + 12) * SYMBOL_BYTES);
        tables.push(word(symbols + 16)..word(symbols + 16) + word(symbols + 20));
        tables.push(word(dynamic + 56)..word(dynamic + 56) + word(dynamic + 60) * 4);
        tables.sort_by_key(|table| table.start);
        tables
    }

    #[test]
    fn a_part_with_other_bytes_is_no_result() {
        let (file, tables) = runtime();
        let image = MachO::read(&file).unwrap();
        let layout = Layout::plan(&image, &tables, None, Order::Shuffled(5)).unwrap();
        let mut new = layout.copy(&image, &tables).unwrap();
        let offset_of = |address| layout.offset_of(address);
        layout.placement.write_references(&image, &tables, &mut new, offset_of).unwrap();
        let chains = layout.new_chains(&image, &tables, &new).unwrap();
        layout.write_headers(&image, &tables, &chains, &mut new).unwrap();
        assert_eq!(layout.check(&image, &tables, &chains, &new), Ok(()));
        let (register_of_an_address, code, text) = ((0, 4), (1, 3), (5, 2));
        for (section, inside) in [register_of_an_address, code, text] {
            let address = layout.placement.addresses[section];
            let mut other = new.clone();
            other[layout.offset_of(address) + inside] ^= 1;
            let checked = layout.check(&image, &tables, &chains, &other);
            assert_eq!(checked, Err(Error::OtherBytes(address)));
        }
    }

    #[test]
    fn every_byte_of_linkedit_belongs_to_a_table() {
        let (file, tables) = runtime();
        let results = [
            compact(&file, &tables, Order::AsLinked).unwrap(),
            compact(&file, &tables, Order::Shuffled(3)).unwrap(),
            without_second_function(),
        ];
        for result in results {
            let image = MachO::read(&result).unwrap();
            let mut end = image.segments.last().unwrap().offset as usize;
            for table in tables_in_linkedit(&result) {
                assert_eq!(table.start, end);
                end = table.end;
            }
            assert_eq!(end, result.len());
        }
    }

    #[test]
    fn a_damaged_runtime_gives_a_result_or_an_error() {
        let (file, tables) = runtime();
        let headers = HEADER_BYTES + u32_at(&file, 20).unwrap() as usize;
        for at in (0..headers).chain((LAST - BASE) as usize..file.len()) {
            for byte in [0, 1, 0x3F, 0x80, 0xFF] {
                let mut damaged = file.clone();
                damaged[at] = byte;
                let _ = compact(&damaged, &tables, Order::Shuffled(1));
                let _ = take_tables_out(&mut damaged);
            }
        }
    }

    #[test]
    fn a_program_does_not_have_the_tables() {
        let (file, _) = runtime();
        let start = start_of_signature(&file).unwrap();
        assert_eq!(file.len() - start, 0x40);
        assert_eq!(take_tables_out(&mut file.clone()), None);
        let mut trailer = vec![0; 32];
        put(&mut trailer, 8, 100_u64.to_le_bytes());
        trailer[24..].copy_from_slice(b"LOKMACUT");
        let tables = [vec![7; 100], trailer].concat();
        let added = tables.len().next_multiple_of(16);
        let mut whole = file[..start].to_vec();
        whole.resize(start + added - tables.len(), 0);
        whole.extend_from_slice(&tables);
        whole.extend_from_slice(&file[start..]);
        let signature = find_command(&whole, |kind, _| kind == command::SIGNATURE).unwrap();
        put(&mut whole, signature + 8, ((start + added) as u32).to_le_bytes());
        assert_eq!(place_of_tables(&whole).len(), tables.len());
        let length = take_tables_out(&mut whole).unwrap();
        whole.truncate(length);
        assert_eq!(place_of_tables(&whole).len(), 0);
        let signature = start_of_signature(&whole).unwrap();
        assert!(signature >= start && signature - start <= 16 && whole.len() == signature + 16);
        let names = tables_in_linkedit(&whole).into_iter().rev().nth(1).unwrap();
        assert_eq!(names.end, signature);
        MachO::read(&whole).unwrap();
    }
}
