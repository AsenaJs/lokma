//! Lays the read-only data and the code of a runtime out anew, and writes every reference to them again.
//!
//! The file that comes out has the same three segments. Its headers and the tables of the dynamic linker keep their
//! place, `.rodata` and the sections behind it follow, then the code, then the data that can be written, which keeps its
//! addresses. Sections that are not loaded (symbols, comments, the tables themselves) and unwind tables stay behind.

use bun_sort::SortByNumber as _;
use core::ops::Range;
use std::collections::BTreeMap;

use crate::dynamic::DynamicTables;
use crate::elf::{self, Image, ProgramHeader, SectionHeader, put, u16_at, u32_at, u64_at};
use crate::rules::{Kept, Rules, flag};
use crate::{Error, Reference, ReferenceKind, Tables, arm64};

const LINE: u64 = 64;
/// How many bytes a new runtime may have beside twice those of the old one: more than padding between sections takes.
const SPARE_BYTES: u64 = 64 << 20;
const HEADER_BYTES: usize = 64;
/// What `bun_trim` reads (`scripts/build/trim/linker-elf.ts`).
const TRIM_TABLE: &[u8] = b".bun_trim";
const RESERVED_SECTION_NUMBERS: u16 = 0xFF00;
/// `SHN_ABS`: defined, without a section.
const NO_SECTION_OF_ITS_OWN: u16 = 0xFFF1;
const DYNAMIC_INIT: u64 = 12;
const DYNAMIC_FINI: u64 = 13;
const DYNAMIC_ENTRY_BYTES: usize = 16;
const SYMBOL_BYTES: usize = 24;
const RELOCATION_BYTES: usize = 24;
/// The relocations with an address as their value, `R_X86_64_RELATIVE` and `R_X86_64_IRELATIVE`.
const RELATIVE: [u32; 2] = [8, 37];
/// `R_AARCH64_RELATIVE` and `R_AARCH64_IRELATIVE`.
const RELATIVE_OF_ARM64: [u32; 2] = [1027, 1032];
const THREAD_LOCAL: u8 = 6;
const STUB_BYTES: usize = 10;
const ADDED_ALIGNMENT: u64 = 16;
/// `LkBuiltin` in `src/quickjs/builtins.h`.
pub(crate) const LENGTH_IN_ROW: usize = 12;
pub(crate) const TEXT_IN_ROW: usize = 16;
const IS_PARTIAL_IN_ROW: usize = 37;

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
    write(&Image::read(runtime)?, tables, None, order)
}

/// The runtime with what `kept` names. `texts` are what the built-in modules in it became, in the order in which
/// [`Kept::texts`] gives them: bytecode, or the texts themselves where the runtime has texts.
///
/// In the place of what is left out stands one of the functions of `src/quickjs/glue/cut.c`: what a program can name
/// throws an error, the few functions that only answer whether a part is there do nothing, and everything else ends the
/// process with a message. The result is
/// checked as in [`compact`].
pub fn cut(
    runtime: &[u8],
    tables: &Tables,
    rules: &Rules,
    kept: &Kept,
    texts: &[Vec<u8>],
    order: Order,
) -> Result<Vec<u8>, Error> {
    if texts.len() != kept.texts.len() {
        return Err(Error::MalformedTables);
    }
    let choice = Choice { rules, kept, texts };
    write(&Image::read(runtime)?, tables, Some(choice), order)
}

fn write(
    image: &Image<'_>,
    tables: &Tables,
    choice: Option<Choice<'_>>,
    order: Order,
) -> Result<Vec<u8>, Error> {
    let layout = Layout::plan(image, tables, choice, order)?;
    let mut file = layout.copy(image, tables)?;
    layout.write_references(image, tables, &mut file)?;
    layout.write_builtins(tables, &mut file)?;
    layout.write_dynamic_tables(image, tables, &mut file)?;
    layout.write_headers(image, tables, &mut file)?;
    layout.check(image, tables, &file)?;
    Ok(file)
}

/// What stays of the runtime in one program.
#[derive(Clone, Copy)]
struct Choice<'a> {
    rules: &'a Rules,
    kept: &'a Kept,
    texts: &'a [Vec<u8>],
}

/// Where a reference leads in the new file.
#[derive(Clone, Copy, PartialEq, Eq)]
enum Aim {
    /// To the same place in its target.
    Target,
    /// To what stands in the place of its target.
    Stub(u64),
    Nothing,
}

/// The functions that are left out and that something still needs.
#[derive(Default)]
struct Wanted {
    /// Those whose addresses are stored or compared.
    addresses: Vec<usize>,
    calls: Vec<usize>,
}

/// A piece of code in the place of functions that are left out.
struct Stub {
    /// It throws an error, because a program can name the function. The others end the process.
    throws: bool,
    /// Where in the new data the name stands that it says.
    name: usize,
    /// The function whose address it is.
    address_of: Option<usize>,
    /// The functions whose calls lead to it.
    called: Vec<usize>,
}

/// How far behind its own place a distance of four bytes starts: an instruction of x86-64 counts from its end.
fn distance_start(image: &Image<'_>) -> u64 {
    if image.is_arm64 { 0 } else { 4 }
}

fn stub_bytes(image: &Image<'_>) -> usize {
    if image.is_arm64 { arm64::STUB_BYTES } else { STUB_BYTES }
}

/// Adds a text with a zero behind it, and gives where it starts.
fn add_text(data: &mut Vec<u8>, text: &[u8]) -> usize {
    let start = data.len();
    data.extend_from_slice(text);
    data.push(0);
    start
}

/// The row of a built-in module, and where its new text stands. Without a length it is the word that would keep the module.
struct NewText {
    table: usize,
    /// Where the row starts in the section of the table.
    row: usize,
    address: u64,
    length: u32,
    is_partial: bool,
}

pub(crate) fn align_up(value: u64, alignment: u64) -> u64 {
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

struct Layout<'c> {
    choice: Option<Choice<'c>>,
    segments: Segments,
    /// The new address of each section of the tables.
    addresses: Vec<u64>,
    /// `.rodata`, `.text`, and every other section of their segments that does not keep its address.
    blocks: Vec<Block>,
    /// The tables in front of `.rodata`, where a cut writes them anew.
    dynamic: Option<DynamicTables>,
    /// The address of the stub that a section has for itself.
    stubs: Vec<Option<u64>>,
    /// The address of the stub for a call of a section. The sections of one part share it.
    calls: Vec<Option<u64>>,
    /// What is new in `.rodata`: the texts of built-in modules, and the names that errors say.
    data: Vec<u8>,
    data_start: u64,
    /// What is new in `.text`.
    stub_code: Vec<u8>,
    stub_start: u64,
    texts: Vec<NewText>,
    read_only_end: u64,
    code: Range<u64>,
    code_offset: u64,
    writable_offset: u64,
}

impl<'c> Layout<'c> {
    fn plan(
        image: &Image<'_>,
        tables: &Tables,
        choice: Option<Choice<'c>>,
        order: Order,
    ) -> Result<Self, Error> {
        let segments = Segments::of(image)?;
        let data = image
            .section(b".rodata")
            .ok_or(Error::Missing("section .rodata"))?;
        let text = image
            .section(b".text")
            .ok_or(Error::Missing("section .text"))?;
        segments.check_sections(image, data, text)?;
        let mut layout = Self {
            choice,
            stubs: vec![None; tables.sections.len()],
            calls: vec![None; tables.sections.len()],
            data: Vec::new(),
            data_start: 0,
            stub_code: Vec::new(),
            stub_start: 0,
            texts: Vec::new(),
            addresses: tables
                .sections
                .iter()
                .map(|section| section.address)
                .collect(),
            blocks: Vec::new(),
            dynamic: None,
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
        if layout.choice.is_some() {
            let is_left_out = |address| {
                let section = tables.section_at(address);
                section.is_some_and(|section| {
                    let is_code = *tables.outputs[tables.sections[section].output as usize] == *b".text";
                    is_code && !layout.stays(section)
                })
            };
            layout.dynamic = DynamicTables::plan(image, is_left_out)?;
            if let Some(tables) = &layout.dynamic {
                let lies_behind = |section: &&SectionHeader| {
                    section.is_loaded()
                        && section.size > 0
                        && (tables.old_end..data.address).contains(&section.address)
                        && *section.name != *TRIM_TABLE
                };
                if image.sections.iter().any(|section| lies_behind(&section)) {
                    return Err(Error::Damaged("something lies behind the dynamic tables"));
                }
            }
        }
        layout.check_data(image, tables)?;
        let wanted = layout.wanted_stubs(image, tables);
        let stubs = layout.collect_data(tables, &wanted);
        (layout.data_start, layout.read_only_end) = layout.place(
            image,
            tables,
            order,
            data,
            layout.end_of_front(image, data),
            layout.data.len() as u64,
            &read_only,
            is_behind_data,
        );
        let base = read_only.address;
        layout.code_offset = align_up(layout.read_only_end - base, LINE);
        let page = image.page();
        let start = base + layout.code_offset + page;
        let is_not_text = |section: &&SectionHeader| section.address != text.address;
        let stub_bytes = (stubs.len() * stub_bytes(image)) as u64;
        let end;
        (layout.stub_start, end) = layout.place(
            image,
            tables,
            order,
            text,
            start,
            stub_bytes,
            &code,
            is_not_text,
        );
        layout.code = start..end;
        layout.write_stubs(image, &stubs)?;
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
        let room = writable.address / page * page;
        if align_up(end, page) > room {
            return Err(Error::NoRoom(end - room));
        }
        let code_end = layout.code_offset + (end - start);
        layout.writable_offset =
            code_end + (writable.address % page + page - code_end % page) % page;
        Ok(layout)
    }

    /// Where `.rodata` starts. A cut runtime does not have the table in front of it, whose only reader trims a runtime by the
    /// addresses of the old one.
    fn end_of_front(&self, image: &Image<'_>, data: &SectionHeader) -> u64 {
        if self.choice.is_none() {
            return data.address;
        }
        if let Some(dynamic) = &self.dynamic {
            return align_up(dynamic.end, LINE);
        }
        let front = image.sections.iter().filter(|section| {
            section.is_loaded() && section.address < data.address && *section.name != *TRIM_TABLE
        });
        let end = front.map(|section| section.address + section.size).max();
        end.map_or(data.address, |end| align_up(end, LINE))
    }

    /// Whether a section is in the new file. What can be written always is, but what only that refers to is not.
    fn stays(&self, section: usize) -> bool {
        self.choice.is_none_or(|choice| choice.kept.lives[section])
    }

    /// Where a reference leads that stands in `source`. `is_call`: it is the target of a call or a jump.
    fn aim(&self, tables: &Tables, source: usize, reference: &Reference, is_call: bool) -> Aim {
        let target = reference.target as usize;
        let Some(choice) = self.choice.filter(|choice| !choice.kept.lives[target]) else {
            return Aim::Target;
        };
        let rules = choice.rules;
        let at = |section: usize| Aim::Stub(self.addresses[section]);
        let is_code = *tables.outputs[tables.sections[target].output as usize] == *b".text";
        if rules.has_flag(source, flag::ZEROED) || !self.stays(source) {
            Aim::Nothing
        } else if !is_code {
            at(rules.stubs.data)
        } else if rules.has_flag(target, flag::SILENT) {
            at(rules.stubs.nothing)
        } else if is_call {
            Aim::Stub(self.calls[target].unwrap_or(0))
        } else {
            Aim::Stub(self.stubs[target].unwrap_or(0))
        }
    }

    /// An error if anything that stays refers to data that is left out. Zeros stand in the place of that, and whoever reads them
    /// takes them for an answer: code that is left out says so, data cannot. What reads none is marked in
    /// `scripts/build/lokma/cut-rules.ts`: a question for a class that nothing makes, and the arm of a task that nothing makes.
    fn check_data(&self, image: &Image<'_>, tables: &Tables) -> Result<(), Error> {
        let Some(choice) = self.choice else {
            return Ok(());
        };
        for (source, _) in self.sources(image, tables) {
            if choice.rules.has_flag(source, flag::READS_NO_LEFT_OUT_DATA) {
                continue;
            }
            let left_out = tables.references_of(source).iter().find(|reference| {
                self.aim(tables, source, reference, false) == Aim::Stub(self.addresses[choice.rules.stubs.data])
            });
            if let Some(reference) = left_out {
                return Err(Error::LeftOutData {
                    source_address: tables.sections[source].address,
                    target: tables.sections[reference.target as usize].address,
                });
            }
        }
        Ok(())
    }

    /// The functions that are left out and that something still needs: an address that is stored or compared has a stub of its
    /// own, and the calls of one part share one.
    fn wanted_stubs(&self, image: &Image<'_>, tables: &Tables) -> Wanted {
        let mut wanted = Wanted::default();
        for (source, start) in self.sources(image, tables) {
            for reference in tables.references_of(source) {
                let is_call = is_call(image, start, reference);
                if self.aim(tables, source, reference, is_call) == Aim::Stub(0) {
                    let list = match is_call {
                        true => &mut wanted.calls,
                        false => &mut wanted.addresses,
                    };
                    list.push(reference.target as usize);
                }
            }
        }
        for list in [&mut wanted.addresses, &mut wanted.calls] {
            list.sort_numbers();
            list.dedup();
        }
        wanted
    }

    /// Fills `data`. Gives for each stub what it is for, and where in `data` the name stands that its error says.
    fn collect_data(&mut self, tables: &Tables, wanted: &Wanted) -> Vec<Stub> {
        let Some(choice) = self.choice else {
            return Vec::new();
        };
        for (&(index, _), text) in choice.kept.texts.iter().zip(choice.texts) {
            let builtin = &choice.rules.builtins[index];
            self.texts.push(NewText {
                table: builtin.table,
                row: choice.rules.row_of(tables, builtin),
                address: self.data.len() as u64,
                length: text.len() as u32,
                is_partial: choice.kept.is_partial(choice.rules, builtin),
            });
            self.data.extend_from_slice(text);
            self.data.push(0);
        }
        for builtin in &choice.rules.builtins {
            let word = choice.rules.word_to_keep(builtin.node);
            let Some(word) = word.filter(|_| !choice.kept.has_node(builtin.node)) else {
                continue;
            };
            self.texts.push(NewText {
                table: builtin.table,
                row: choice.rules.row_of(tables, builtin),
                address: add_text(&mut self.data, word) as u64,
                length: 0,
                is_partial: false,
            });
        }
        let mut stubs = Vec::new();
        let mut parts: BTreeMap<Vec<u8>, usize> = BTreeMap::new();
        let mut part_of = |data: &mut Vec<u8>, target| {
            let part = choice.rules.part_of(choice.kept, target);
            *parts.entry(part).or_insert_with_key(|part| add_text(data, part))
        };
        for &target in &wanted.addresses {
            let (throws, name) = match choice.rules.name_of(target) {
                Some(name) => (true, add_text(&mut self.data, name)),
                None => (false, part_of(&mut self.data, target)),
            };
            stubs.push(Stub {
                throws,
                name,
                address_of: Some(target),
                called: Vec::new(),
            });
        }
        let mut calls: BTreeMap<usize, Vec<usize>> = BTreeMap::new();
        for &target in &wanted.calls {
            let name = part_of(&mut self.data, target);
            calls.entry(name).or_default().push(target);
        }
        stubs.extend(calls.into_iter().map(|(name, called)| Stub {
            throws: false,
            name,
            address_of: None,
            called,
        }));
        stubs
    }

    /// `mov edx, <name>` in front of a jump to the function that throws, or `mov edi, <name>` in front of one to the function
    /// that ends the process. For arm64 the same in three instructions.
    fn write_stubs(&mut self, image: &Image<'_>, stubs: &[Stub]) -> Result<(), Error> {
        let Some(choice) = self.choice else {
            return Ok(());
        };
        for stub in stubs {
            let start = self.stub_start + self.stub_code.len() as u64;
            if let Some(target) = stub.address_of {
                self.stubs[target] = Some(start);
            }
            for &target in &stub.called {
                self.calls[target] = Some(start);
            }
            let name = self.data_start + stub.name as u64;
            if image.is_arm64 {
                let aim = match stub.throws {
                    true => choice.rules.stubs.throw,
                    false => choice.rules.stubs.call,
                };
                let code = arm64::stub(stub.throws, start, name, self.addresses[aim])?;
                self.stub_code.extend_from_slice(&code);
                continue;
            }
            let name = i32::try_from(name).map_err(|_| Error::OutOfReach(start))?;
            let (load, aim) = match stub.throws {
                true => (0xBA, choice.rules.stubs.throw),
                false => (0xBF, choice.rules.stubs.call),
            };
            let end = start + STUB_BYTES as u64;
            let distance = i32::try_from(self.addresses[aim] as i64 - end as i64);
            let distance = distance.map_err(|_| Error::OutOfReach(start))?;
            self.stub_code.push(load);
            self.stub_code.extend_from_slice(&name.to_le_bytes());
            self.stub_code.push(0xE9);
            self.stub_code.extend_from_slice(&distance.to_le_bytes());
        }
        for text in &mut self.texts {
            text.address += self.data_start;
        }
        Ok(())
    }

    /// Places the parts of `main` that stay from `start` on, then `added` new bytes, and behind them the other sections of
    /// `segment` that `is_moved` names. Gives the start of the new bytes and the end of everything.
    fn place(
        &mut self,
        image: &Image<'_>,
        tables: &Tables,
        order: Order,
        main: &SectionHeader,
        start: u64,
        added: u64,
        segment: &ProgramHeader,
        is_moved: impl Fn(&&SectionHeader) -> bool,
    ) -> (u64, u64) {
        let mut parts: Vec<usize> = (0..tables.sections.len())
            .filter(|&index| main.contains(tables.sections[index].address) && self.stays(index))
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
        end = align_up(end, ADDED_ALIGNMENT);
        let added_start = end;
        end += added;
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
        (added_start, end)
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
        if let Some(index) = tables
            .section_at(address)
            .filter(|&index| self.stays(index))
        {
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
        let Block { old, new } = &self.blocks[0];
        let unmoved = old.start.min(new.start) - read_only.address;
        copy(read_only.offset as usize, 0, unmoved)?;
        copy(
            writable.offset as usize,
            self.writable_offset as usize,
            writable.file_size,
        )?;
        for (index, (section, &address)) in tables.sections.iter().zip(&self.addresses).enumerate()
        {
            if self.is_moved(section.address) && self.stays(index) {
                let from = image
                    .offset_of(section.address)
                    .ok_or(Error::UnknownAddress(section.address))?;
                copy(from, self.offset_of(address), section.size)?;
            }
        }
        for (bytes, start) in [
            (&self.data, self.data_start),
            (&self.stub_code, self.stub_start),
        ] {
            let at = self.offset_of(start);
            file[at..at + bytes.len()].copy_from_slice(bytes);
        }
        if let Some(tables) = &self.dynamic {
            let section = image
                .section(b".dynamic")
                .ok_or(Error::Missing("section .dynamic"))?;
            let start = self.offset_of(section.address);
            let end = self.blocks[0].new.start;
            let entries = start..start + section.size as usize;
            tables.write(&mut file, |address| self.offset_of(address), end, entries)?;
        }
        Ok(file)
    }

    /// Whether `address` lies in a section of the old file that does not keep its place.
    fn is_moved(&self, address: u64) -> bool {
        self.blocks.iter().any(|block| block.old.contains(&address))
    }

    /// The sections of the new file that have references, with where they stand in the old one.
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
            .filter(|&(index, section)| {
                self.stays(index) || section.address >= self.segments.writable.address
            })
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
        for (source, old_start) in self.sources(image, tables) {
            let start = self.offset_of(self.addresses[source]);
            for reference in tables.references_of(source) {
                let at = start + reference.offset as usize;
                let place = self.addresses[source] + u64::from(reference.offset);
                let is_call = is_call(image, old_start, reference);
                let aim = self.aim(tables, source, reference, is_call);
                let shift = shift_of(reference.target as usize);
                if reference.kind.is_in_instruction() {
                    let word = u32_at(file, at)?;
                    let old_place = tables.sections[source].address + u64::from(reference.offset);
                    let led_to = arm64::read(reference.kind, word, old_place)?;
                    let address = match (reference.kind, aim) {
                        (ReferenceKind::ToUnmovedPage21, _) => led_to,
                        (_, Aim::Nothing) => place,
                        (_, Aim::Stub(address)) => address,
                        (ReferenceKind::Page21, Aim::Target) => self.addresses[reference.target as usize]
                            .wrapping_add_signed(reference.addend.into()),
                        (_, Aim::Target) => led_to.wrapping_add_signed(shift),
                    };
                    let word = arm64::write(reference.kind, word, place, address)?;
                    put(file, at, word.to_le_bytes());
                    continue;
                }
                let value = match (reference.kind, aim) {
                    (ReferenceKind::Mark, _) => continue,
                    (ReferenceKind::ToUnmoved32, _) => {
                        i64::from(u32_at(file, at)?.cast_signed()) - shift_of(source)
                    }
                    (_, Aim::Nothing) => 0,
                    (ReferenceKind::Absolute64, Aim::Target) => {
                        u64_at(file, at)?.wrapping_add_signed(shift).cast_signed()
                    }
                    (ReferenceKind::Absolute32, Aim::Target) => {
                        i64::from(u32_at(file, at)?.cast_signed()) + shift
                    }
                    (ReferenceKind::Relative32, Aim::Target) => {
                        i64::from(u32_at(file, at)?.cast_signed()) + shift - shift_of(source)
                    }
                    (ReferenceKind::Relative32, Aim::Stub(address)) => {
                        address as i64 - (place + distance_start(image)) as i64
                    }
                    (_, Aim::Stub(address)) => address as i64,
                    (_, Aim::Target) => return Err(Error::MalformedTables),
                };
                if reference.kind == ReferenceKind::Absolute64 {
                    put(file, at, value.to_le_bytes());
                } else {
                    let value = i32::try_from(value).map_err(|_| Error::OutOfReach(place))?;
                    put(file, at, value.to_le_bytes());
                }
            }
        }
        Ok(())
    }

    /// Gives the rows of `lk_builtin_modules` and `lk_builtin_functions` their new texts, and those without one no
    /// length.
    fn write_builtins(&self, tables: &Tables, file: &mut [u8]) -> Result<(), Error> {
        let Some(choice) = self.choice else {
            return Ok(());
        };
        for builtin in &choice.rules.builtins {
            let table = self.offset_of(self.addresses[builtin.table]);
            let row = table + choice.rules.row_of(tables, builtin);
            put(file, row + LENGTH_IN_ROW, 0_u32.to_le_bytes());
        }
        for text in &self.texts {
            let row = self.offset_of(self.addresses[text.table]) + text.row;
            put(file, row + LENGTH_IN_ROW, text.length.to_le_bytes());
            put(file, row + TEXT_IN_ROW, text.address.to_le_bytes());
            put(file, row + IS_PARTIAL_IN_ROW, [u8::from(text.is_partial)]);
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
        let mut rewrite = |at: usize, is_symbol: bool| -> Result<(), Error> {
            let address = u64_at(file, at)?;
            let is_left_out = tables
                .section_at(address)
                .is_some_and(|section| !self.stays(section) && self.is_moved(address));
            if is_symbol && is_left_out {
                put(file, at, 0_u64.to_le_bytes());
                put(file, at - 2, 0_u16.to_le_bytes());
                return Ok(());
            }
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
            let new = (self.dynamic.as_ref()).and_then(|tables| tables.place_of(name.as_bytes()));
            let start = self.offset_of(new.map_or(section.address, |(address, _)| address));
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
                    _ if image.is_arm64 => RELATIVE_OF_ARM64.contains(&u32_at(entry, 8)?),
                    _ => RELATIVE.contains(&u32_at(entry, 8)?),
                };
                let index = match &self.dynamic {
                    Some(tables) if name == ".dynsym" => tables.symbol(index),
                    _ => Some(index),
                };
                if let Some(index) = index.filter(|_| has_address) {
                    rewrite(start + index * entry_bytes + value_at, name == ".dynsym")?;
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
            let is_left_out = *section.name == *b".eh_frame"
                || *section.name == *TRIM_TABLE && self.choice.is_some();
            section.is_loaded() && !is_left_out || section.kind == 0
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
        let mut names = vec![0];
        let mut headers = Vec::new();
        let mut places = Vec::new();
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
            let number = (headers.len() / elf::SECTION_HEADER_BYTES) as u16;
            places.push((section.address..section.address + section.size, number));
            section.write(name, &mut headers);
        }
        self.name_sections_of_symbols(image, file, &places)?;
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

    /// Gives each symbol that has a section the number of its header, found by its address: the runtime is stripped, and its
    /// own numbers are from before that. The dynamic linker takes a symbol without a section for one of another library.
    fn name_sections_of_symbols(
        &self,
        image: &Image<'_>,
        file: &mut [u8],
        places: &[(Range<u64>, u16)],
    ) -> Result<(), Error> {
        let Some(symbols) = image.section(b".dynsym") else {
            return Ok(());
        };
        let new = (self.dynamic.as_ref()).and_then(|tables| tables.place_of(b".dynsym"));
        let (address, size) = new.unwrap_or((symbols.address, symbols.size));
        let start = self.offset_of(address);
        for at in (start..start + size as usize).step_by(SYMBOL_BYTES) {
            let old = u16_at(file, at + 6)?;
            if old == 0 || old >= RESERVED_SECTION_NUMBERS {
                continue;
            }
            let address = u64_at(file, at + 8)?;
            let mut found = places.iter().filter(|(place, _)| place.contains(&address));
            let number = found.next().map_or(NO_SECTION_OF_ITS_OWN, |&(_, number)| number);
            put(file, at + 6, number.to_le_bytes());
        }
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
        let new = (self.dynamic.as_ref()).and_then(|tables| tables.place_of(&section.name));
        if let Some((address, size)) = new {
            (section.address, section.size) = (address, size);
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
                        kind => arm64::read(kind, u32_at(data, start + offset)?, place)?,
                    })
                };
                let before = led_to(image.data, old_start, old_address)?;
                let actual = led_to(file, new_start, new_address)?;
                let is_call = is_call(image, old_start, reference);
                let expected = match (reference.kind, self.aim(tables, source, reference, is_call))
                {
                    (ReferenceKind::Mark, _) => before,
                    (kind, _) if kind.is_to_unmoved() => before,
                    (ReferenceKind::Page21, Aim::Target) => {
                        let led_to = |start: u64| {
                            arm64::seen(reference.kind, start.wrapping_add_signed(reference.addend.into()))
                        };
                        if before != led_to(tables.sections[target].address) {
                            return Err(Error::MalformedTables);
                        }
                        led_to(self.addresses[target])
                    }
                    (kind, Aim::Stub(address)) if kind.is_in_instruction() => arm64::seen(kind, address),
                    (kind, Aim::Nothing) if kind.is_in_instruction() => {
                        arm64::seen(kind, new_address + offset as u64)
                    }
                    (kind, Aim::Target) => arm64::seen(
                        kind,
                        before
                            .wrapping_sub(tables.sections[target].address)
                            .wrapping_add(self.addresses[target]),
                    ),
                    (ReferenceKind::Relative32, Aim::Stub(address)) => {
                        address - distance_start(image)
                    }
                    (_, Aim::Stub(address)) => address,
                    (ReferenceKind::Relative32, Aim::Nothing) => new_address + offset as u64,
                    (_, Aim::Nothing) => 0,
                };
                let is_new_text = self
                    .texts
                    .iter()
                    .any(|text| text.table == source && text.row + TEXT_IN_ROW == offset);
                if actual != expected && !is_new_text {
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

/// Whether the four bytes of a reference are the distance of a call or a jump.
fn is_call(image: &Image<'_>, start: usize, reference: &Reference) -> bool {
    if image.is_arm64 {
        return reference.kind == ReferenceKind::Branch26;
    }
    let before = |bytes: usize| {
        let at = (start + reference.offset as usize).checked_sub(bytes)?;
        image.data.get(at).copied()
    };
    let is_far_jump = before(2) == Some(0x0F) && before(1).is_some_and(|byte| byte & 0xF0 == 0x80);
    reference.kind == ReferenceKind::Relative32
        && (matches!(before(1), Some(0xE8 | 0xE9)) || is_far_jump)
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
pub(crate) mod tests {
    use super::*;
    use crate::length_of_tables;
    use crate::rules::Stubs;

    const BASE: u64 = 0x20_0000;
    const DATA: u64 = 0x20_1000;
    pub(crate) const CODE: u64 = 0x20_4040;
    const WRITABLE: u64 = 0x20_8080;

    /// Two sections of data, two of code, and one that can be written:
    ///
    /// - `.rodata` has a pointer to the second function, and bytes that nothing refers to,
    /// - the first function reads the first data and calls the second function, by distance,
    /// - the second function has the address of the first in four bytes, and reads the writable data by distance,
    /// - the writable data has a pointer to eight bytes in front of the second data.
    pub(crate) fn runtime() -> (Vec<u8>, Tables) {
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
            (".shstrtab", elf::STRING_TABLE, 0, 0, 0x2010, 0x100),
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
            addend: 0,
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

    /// [`runtime`] with code of arm64: the first function takes the address of the bytes of nobody, reads the writable data
    /// and calls the second one, which branches back and has a page of the writable data that never moves.
    fn runtime_for_arm64() -> (Vec<u8>, Tables) {
        let (mut file, _) = runtime();
        let text = DATA + 0x28;
        let mut code = |place: u64, kind, word: u32, address: u64| {
            let word = arm64::write(kind, word, place, address).unwrap();
            put(&mut file, (0x1040 + place - CODE) as usize, word.to_le_bytes());
        };
        code(CODE, ReferenceKind::Page21, 0x9000_0000, text);
        code(CODE + 4, ReferenceKind::Offset12, 0x9100_0000, text);
        code(CODE + 8, ReferenceKind::Page21, 0x9000_0001, WRITABLE);
        code(CODE + 12, ReferenceKind::Offset12, 0xF940_0021, WRITABLE);
        code(CODE + 16, ReferenceKind::Branch26, 0x9400_0000, CODE + 0x20);
        code(CODE + 0x20, ReferenceKind::Branch19, 0xB400_0000, CODE);
        code(CODE + 0x24, ReferenceKind::ToUnmovedPage21, 0x9000_0002, WRITABLE);
        let to = |offset, kind, target, addend| Reference {
            offset,
            kind,
            target,
            addend,
        };
        let tables = Tables::of(
            &[".rodata", ".text", ".data"],
            &[
                (DATA, 8, 8, 0, &[to(0, ReferenceKind::Absolute64, 3, 0)]),
                (DATA + 0x20, 0x10, 16, 0, &[]),
                (
                    CODE,
                    0x20,
                    16,
                    1,
                    &[
                        to(0, ReferenceKind::Page21, 1, 8),
                        to(4, ReferenceKind::Offset12, 1, 0),
                        to(8, ReferenceKind::Page21, 4, 0),
                        to(12, ReferenceKind::Offset12, 4, 0),
                        to(16, ReferenceKind::Branch26, 3, 0),
                    ],
                ),
                (
                    CODE + 0x20,
                    0x20,
                    16,
                    1,
                    &[
                        to(0, ReferenceKind::Branch19, 2, 0),
                        to(4, ReferenceKind::ToUnmovedPage21, 3, 0),
                    ],
                ),
                (WRITABLE, 8, 8, 2, &[to(0, ReferenceKind::Absolute64, 1, 0)]),
            ],
        );
        (file, tables)
    }

    #[test]
    fn code_of_arm64_leads_to_the_same_places_in_every_order() {
        let (file, tables) = runtime_for_arm64();
        for order in [Order::AsLinked]
            .into_iter()
            .chain((1..9).map(Order::Shuffled))
        {
            let result = compact(&file, &tables, order).unwrap();
            let image = Image::read(&result).unwrap();
            let first = image.entry;
            let led_to = |kind, place| arm64::read(kind, word(&image, place) as u32, place).unwrap();
            let second = led_to(ReferenceKind::Branch26, first + 16);
            let text = led_to(ReferenceKind::Page21, first) + led_to(ReferenceKind::Offset12, first + 4);
            let text = image.offset_of(text).unwrap();
            assert_eq!(&result[text..text + 8], b" nobody.");
            let data = led_to(ReferenceKind::Page21, first + 8) + led_to(ReferenceKind::Offset12, first + 12);
            assert_eq!(data, WRITABLE);
            assert_eq!(led_to(ReferenceKind::Branch19, second), first);
            assert_eq!(led_to(ReferenceKind::ToUnmovedPage21, second + 4), WRITABLE & !0xFFF);
        }
        let mut streams = streams_of(&tables);
        streams[9][0] = 2 * 0x1008;
        let wrong = Tables::decode(&encode(&streams)).unwrap();
        assert!(compact(&file, &wrong, Order::AsLinked).is_err());
    }

    /// Cuts [`runtime`] with `extra` flags for the second function, which nothing lets stay. The first function stands in
    /// for all stubs, and the bytes of nobody for data that is left out.
    fn without_second_function(extra: u8, names: &[(u32, &str)], order: Order) -> Vec<u8> {
        cut_without_second_function(&runtime(), extra, names, order)
    }

    fn cut_without_second_function(
        (file, tables): &(Vec<u8>, Tables),
        extra: u8,
        names: &[(u32, &str)],
        order: Order,
    ) -> Vec<u8> {
        let explicit = flag::ROOT | flag::EXPLICIT;
        let stubs = Stubs {
            call: 2,
            throw: 2,
            nothing: 2,
            data: 1,
        };
        let rules = Rules::of(&[explicit, 0, explicit, extra, flag::ROOT], names, stubs);
        let kept = rules.keep(tables, []);
        let stays: Vec<bool> = (0..5).map(|section| kept.has_node(section)).collect();
        assert_eq!(stays, [true, true, true, false, true]);
        cut(file, tables, &rules, &kept, &[], order).unwrap()
    }

    #[test]
    fn a_function_that_is_left_out_has_one_address_and_says_its_name() {
        for order in [Order::AsLinked, Order::Shuffled(3)] {
            let result = without_second_function(0, &[(3, "Bun.second")], order);
            let image = Image::read(&result).unwrap();
            let first = image.entry;
            let stub = word(&image, follow(&image, first));
            assert_eq!(follow(&image, first + 4) + 4, stub);
            let code = image.offset_of(stub).unwrap();
            assert_eq!((result[code], result[code + 5]), (0xBA, 0xE9));
            let name = u64::from(word(&image, stub + 1) as u32);
            let name = image.offset_of(name).unwrap();
            assert_eq!(&result[name..name + 11], b"Bun.second\0");
            assert_eq!(follow(&image, stub + 6) + 4, first);
        }
    }

    #[test]
    fn a_function_that_no_program_can_name_ends_the_process_with_its_part() {
        let result = without_second_function(0, &[], Order::AsLinked);
        let image = Image::read(&result).unwrap();
        let stub = word(&image, follow(&image, image.entry));
        let code = image.offset_of(stub).unwrap();
        assert_eq!((result[code], result[code + 5]), (0xBF, 0xE9));
        let part = u64::from(word(&image, stub + 1) as u32);
        assert_eq!(result[image.offset_of(part).unwrap()], 0);
        assert_eq!(follow(&image, stub + 6) + 4, image.entry);
    }

    #[test]
    fn a_cut_runtime_has_no_table_for_trimming() {
        let with_table = runtime_with(&[
            (".note.bun", 7, 2, BASE + 0x200, 0x200, 0x10),
            (".bun_trim", 1, 2, BASE + 0x300, 0x300, 0xD00),
        ]);
        let result = cut_without_second_function(&with_table, 0, &[], Order::AsLinked);
        let image = Image::read(&result).unwrap();
        assert!(image.section(b".bun_trim").is_none());
        assert_eq!(image.section(b".rodata").unwrap().address, BASE + 0x240);
        assert_eq!(result[..0x18], with_table.0[..0x18]);
        assert_eq!(result[0x200..0x210], with_table.0[0x200..0x210]);
        let before = cut_without_second_function(&runtime(), 0, &[], Order::AsLinked);
        let before = Image::read(&before).unwrap();
        assert_eq!(
            before.programs[0].file_size - image.programs[0].file_size,
            0x1000 - 0x240
        );
        let whole = compact(&with_table.0, &with_table.1, Order::AsLinked).unwrap();
        let whole = Image::read(&whole).unwrap();
        assert!(whole.section(b".bun_trim").is_some());
    }

    #[test]
    fn a_silent_function_that_is_left_out_does_nothing() {
        let result = without_second_function(flag::SILENT, &[], Order::AsLinked);
        let image = Image::read(&result).unwrap();
        assert_eq!(word(&image, follow(&image, image.entry)), image.entry);
    }

    #[test]
    fn a_table_can_have_zeros_for_what_is_left_out() {
        let (file, tables) = runtime();
        let explicit = flag::ROOT | flag::EXPLICIT;
        let stubs = Stubs {
            call: 2,
            throw: 2,
            nothing: 2,
            data: 1,
        };
        let flags = [explicit | flag::ZEROED, 0, explicit, 0, flag::ROOT];
        let rules = Rules::of(&flags, &[], stubs);
        let kept = rules.keep(&tables, []);
        let result = cut(&file, &tables, &rules, &kept, &[], Order::AsLinked).unwrap();
        let image = Image::read(&result).unwrap();
        assert_eq!(word(&image, follow(&image, image.entry)), 0);
    }

    #[test]
    fn a_table_of_distances_that_moves_can_have_zeros_too() {
        let (file, tables) = runtime();
        let explicit = flag::ROOT | flag::EXPLICIT;
        let stubs = Stubs {
            call: 2,
            throw: 2,
            nothing: 2,
            data: 1,
        };
        let flags = [0, 0, explicit | flag::ZEROED, flag::ROOT, flag::ROOT];
        let rules = Rules::of(&flags, &[], stubs);
        let kept = rules.keep(&tables, []);
        let places: Vec<u64> = (0..8)
            .map(|seed| {
                let order = Order::Shuffled(seed);
                let result = cut(&file, &tables, &rules, &kept, &[], order).unwrap();
                let image = Image::read(&result).unwrap();
                assert_eq!(word(&image, image.entry) as u32, 0);
                image.entry
            })
            .collect();
        assert!(places.iter().any(|place| *place != places[0]));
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
        put(&mut file, 0x408, u64::from(RELATIVE[0]).to_le_bytes());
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

    /// [`runtime`] with all tables of the dynamic linker, that export both functions, and with `behind` after the last.
    fn runtime_with_every_table(behind: &str) -> (Vec<u8>, Tables) {
        const WRITABLE_HEADER: usize = 64 + 2 * elf::PROGRAM_HEADER_BYTES;
        let at = |offset: u64, size: u64| (BASE + offset, offset, size);
        let tables = [
            (".dynsym", 11, at(0x200, 72)),
            (".gnu.version", 0x6FFF_FFFF, at(0x248, 6)),
            (".gnu.version_d", 0x6FFF_FFFD, at(0x250, 28)),
            (".gnu.version_r", 0x6FFF_FFFE, at(0x270, 32)),
            (".gnu.hash", 0x6FFF_FFF6, at(0x290, 0x20)),
            (".hash", 5, at(0x2B0, 0x20)),
            (".dynstr", 3, at(0x2D0, 6)),
            (".rela.dyn", 4, at(0x2D8, 24)),
            (".rela.plt", 4, at(0x2F0, 0)),
            (behind, 1, at(0x2F0, 8)),
            (".dynamic", 6, (WRITABLE + 0x10, 0x1090, 32)),
        ];
        let headers = tables
            .map(|(name, kind, (address, offset, size))| (name, kind, 2, address, offset, size));
        let (mut file, tables) = runtime_with(&headers);
        for (index, name, value) in [(1, 1_u32, CODE), (2, 3, CODE + 0x20)] {
            let at = 0x200 + index * SYMBOL_BYTES;
            put(&mut file, at, name.to_le_bytes());
            put(&mut file, at + 6, 6_u16.to_le_bytes());
            put(&mut file, at + 8, value.to_le_bytes());
        }
        for (at, value) in [
            (0x25C, 20_u32),
            (0x264, 1),
            (0x274, 1),
            (0x278, 16),
            (0x288, 1),
            (0x294, 1),
        ] {
            put(&mut file, at, value.to_le_bytes());
        }
        file[0x2D0..0x2D6].copy_from_slice(b"\0a\0bb\0");
        put(&mut file, 0x2D8, WRITABLE.to_le_bytes());
        put(&mut file, 0x2E0, u64::from(RELATIVE[0]).to_le_bytes());
        put(&mut file, 0x2E8, CODE.to_le_bytes());
        for (at, value) in [
            (0x1090, 5),
            (0x1098, BASE + 0x2D0),
            (0x10A0, 10),
            (0x10A8, 6),
            (WRITABLE_HEADER + 32, 0x30),
            (WRITABLE_HEADER + 40, 0x30),
        ] {
            put(&mut file, at, value.to_le_bytes());
        }
        (file, tables)
    }

    #[test]
    fn a_name_that_leads_nowhere_leaves_every_table() {
        let cut_with = |behind, of_code| {
            let (file, tables) = runtime_with_every_table(behind);
            let stubs = Stubs {
                call: 2,
                throw: 2,
                nothing: 2,
                data: 1,
            };
            let rules = Rules::of(
                &[0, 0, flag::ROOT | flag::EXPLICIT | of_code, 0, flag::ROOT],
                &[],
                stubs,
            );
            let kept = rules.keep(&tables, []);
            cut(&file, &tables, &rules, &kept, &[], Order::AsLinked)
        };
        let result = cut_with(".bun_trim", flag::READS_NO_LEFT_OUT_DATA).unwrap();
        let image = Image::read(&result).unwrap();
        let bytes_of = |name: &[u8]| image.bytes_of(image.section(name).unwrap()).unwrap();
        assert_eq!(bytes_of(b".dynsym").len(), 2 * SYMBOL_BYTES);
        assert_eq!(bytes_of(b".dynstr"), b"\0a\0");
        assert_eq!(bytes_of(b".rela.dyn").len(), 24);
        let dynamic = bytes_of(b".dynamic");
        let names = image.section(b".dynstr").unwrap().address;
        assert_eq!(u64_at(dynamic, 8), Ok(names));
        assert_eq!(u64_at(dynamic, 24), Ok(3));
        assert!(matches!(
            cut_with(".strange", flag::READS_NO_LEFT_OUT_DATA),
            Err(Error::Damaged(_))
        ));
        assert!(matches!(
            cut_with(".bun_trim", 0),
            Err(Error::LeftOutData { .. })
        ));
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
    fn a_symbol_stays_defined_when_its_section_has_an_old_number() {
        let (mut file, tables) = runtime_with_dynamic_tables();
        put(&mut file, 0x200 + 4 * SYMBOL_BYTES + 6, 40_u16.to_le_bytes());
        let result = compact(&file, &tables, Order::AsLinked).unwrap();
        let image = Image::read(&result).unwrap();
        let number = u16_at(&result, 0x200 + 4 * SYMBOL_BYTES + 6).unwrap();
        assert_eq!(*image.sections[number as usize].name, *b".data");
        assert_eq!(u16_at(&result, 0x200 + 3 * SYMBOL_BYTES + 6), Ok(0));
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

    /// The ten streams of numbers that the build writes, those of `gap` and `target` with their signs folded in.
    fn streams_of(tables: &Tables) -> [Vec<u64>; 10] {
        let folded = |value: i64| ((value << 1) ^ (value >> 63)).cast_unsigned();
        let mut streams: [Vec<u64>; 10] = Default::default();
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
            addend,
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
                if reference.kind == ReferenceKind::Page21 {
                    addend.push(folded(reference.addend.into()));
                }
            }
        }
        streams
    }

    fn encode(streams: &[Vec<u64>; 10]) -> Vec<u8> {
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
            addend: 0,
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
