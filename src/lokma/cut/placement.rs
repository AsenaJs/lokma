//! Where everything that moves goes, and what every reference to it becomes: the half of a cut that is the same for each
//! format of an executable.
//!
//! A format ([`crate::compact`] for ELF, [`crate::macho`] for Mach-O) gives the sections their new addresses, and writes the
//! headers and the tables of the dynamic linker.

use bun_sort::SortByNumber as _;
use std::collections::BTreeMap;

use crate::elf::{put, u32_at, u64_at};
use crate::rules::{Kept, Rules, flag};
use crate::{Error, Reference, ReferenceKind, Tables, arm64};

const STUB_BYTES: usize = 10;
/// `LkBuiltin` in `src/quickjs/builtins.h`.
pub(crate) const LENGTH_IN_ROW: usize = 12;
pub(crate) const TEXT_IN_ROW: usize = 16;
const IS_PARTIAL_IN_ROW: usize = 37;

/// An executable whose references can be read.
pub(crate) trait Runtime {
    fn is_arm64(&self) -> bool;

    /// The bytes of the file, in which every pointer is an address.
    fn data(&self) -> &[u8];

    /// Where the byte at `address` stands in [`Runtime::data`].
    fn offset_of(&self, address: u64) -> Option<usize>;

    /// Whether the section at `address` is in the new file even if nothing lets it stay, because it can be written.
    fn keeps_all_at(&self, address: u64) -> bool;
}

/// What stays of the runtime in one program.
#[derive(Clone, Copy)]
pub(crate) struct Choice<'a> {
    pub(crate) rules: &'a Rules,
    pub(crate) kept: &'a Kept,
    pub(crate) texts: &'a [Vec<u8>],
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
pub(crate) struct Wanted {
    /// Those whose addresses are stored or compared.
    addresses: Vec<usize>,
    calls: Vec<usize>,
}

/// A piece of code in the place of functions that are left out.
pub(crate) struct Stub {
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
fn distance_start(runtime: &impl Runtime) -> u64 {
    if runtime.is_arm64() { 0 } else { 4 }
}

/// How many bytes the code of one stub has.
pub(crate) fn stub_bytes(is_arm64: bool) -> usize {
    if is_arm64 {
        arm64::STUB_BYTES
    } else {
        STUB_BYTES
    }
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

/// What stands where in the new file.
pub(crate) struct Placement<'c> {
    pub(crate) choice: Option<Choice<'c>>,
    /// The new address of each section of the tables.
    pub(crate) addresses: Vec<u64>,
    /// The address of the stub that a section has for itself.
    stubs: Vec<Option<u64>>,
    /// The address of the stub for a call of a section. The sections of one part share it.
    calls: Vec<Option<u64>>,
    /// What is new in `.rodata`: the texts of built-in modules, and the names that errors say.
    pub(crate) data: Vec<u8>,
    pub(crate) data_start: u64,
    /// What is new in `.text`.
    pub(crate) stub_code: Vec<u8>,
    pub(crate) stub_start: u64,
    texts: Vec<NewText>,
}

impl<'c> Placement<'c> {
    /// Everything at its old address.
    pub(crate) fn new(tables: &Tables, choice: Option<Choice<'c>>) -> Self {
        Self {
            choice,
            addresses: tables
                .sections
                .iter()
                .map(|section| section.address)
                .collect(),
            stubs: vec![None; tables.sections.len()],
            calls: vec![None; tables.sections.len()],
            data: Vec::new(),
            data_start: 0,
            stub_code: Vec::new(),
            stub_start: 0,
            texts: Vec::new(),
        }
    }

    /// Whether a section is in the new file. What can be written always is, but what only that refers to is not.
    pub(crate) fn stays(&self, section: usize) -> bool {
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
    pub(crate) fn check_data(&self, runtime: &impl Runtime, tables: &Tables) -> Result<(), Error> {
        let Some(choice) = self.choice else {
            return Ok(());
        };
        for (source, _) in self.sources(runtime, tables) {
            if choice.rules.has_flag(source, flag::READS_NO_LEFT_OUT_DATA) {
                continue;
            }
            let left_out = tables.references_of(source).iter().find(|reference| {
                self.aim(tables, source, reference, false)
                    == Aim::Stub(self.addresses[choice.rules.stubs.data])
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
    pub(crate) fn wanted_stubs(&self, runtime: &impl Runtime, tables: &Tables) -> Wanted {
        let mut wanted = Wanted::default();
        for (source, start) in self.sources(runtime, tables) {
            for reference in tables.references_of(source) {
                let is_call = is_call(runtime, start, reference);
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
    pub(crate) fn collect_data(&mut self, tables: &Tables, wanted: &Wanted) -> Vec<Stub> {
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
            *parts
                .entry(part)
                .or_insert_with_key(|part| add_text(data, part))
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
    pub(crate) fn write_stubs(&mut self, is_arm64: bool, stubs: &[Stub]) -> Result<(), Error> {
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
            if is_arm64 {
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

    /// The sections of the new file that have references, with where they stand in the old one.
    fn sources<'t>(
        &'t self,
        runtime: &'t impl Runtime,
        tables: &'t Tables,
    ) -> impl Iterator<Item = (usize, usize)> + 't {
        tables
            .sections
            .iter()
            .enumerate()
            .filter(|&(index, _)| !tables.references_of(index).is_empty())
            .filter(|&(index, section)| self.stays(index) || runtime.keeps_all_at(section.address))
            .filter_map(|(index, section)| Some((index, runtime.offset_of(section.address)?)))
    }

    /// Writes every reference of the new `file`, in which `offset_of` says where an address stands. The sections are in it as
    /// they were.
    pub(crate) fn write_references(
        &self,
        runtime: &impl Runtime,
        tables: &Tables,
        file: &mut [u8],
        offset_of: impl Fn(u64) -> usize,
    ) -> Result<(), Error> {
        let shift_of =
            |index: usize| self.addresses[index] as i64 - tables.sections[index].address as i64;
        for (source, old_start) in self.sources(runtime, tables) {
            let start = offset_of(self.addresses[source]);
            for reference in tables.references_of(source) {
                let at = start + reference.offset as usize;
                let place = self.addresses[source] + u64::from(reference.offset);
                let is_call = is_call(runtime, old_start, reference);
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
                        (ReferenceKind::Page21, Aim::Target) => self.addresses
                            [reference.target as usize]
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
                        address as i64 - (place + distance_start(runtime)) as i64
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
    pub(crate) fn write_builtins(
        &self,
        tables: &Tables,
        file: &mut [u8],
        offset_of: impl Fn(u64) -> usize,
    ) -> Result<(), Error> {
        let Some(choice) = self.choice else {
            return Ok(());
        };
        for builtin in &choice.rules.builtins {
            let table = offset_of(self.addresses[builtin.table]);
            let row = table + choice.rules.row_of(tables, builtin);
            put(file, row + LENGTH_IN_ROW, 0_u32.to_le_bytes());
        }
        for text in &self.texts {
            let row = offset_of(self.addresses[text.table]) + text.row;
            put(file, row + LENGTH_IN_ROW, text.length.to_le_bytes());
            put(file, row + TEXT_IN_ROW, text.address.to_le_bytes());
            put(file, row + IS_PARTIAL_IN_ROW, [u8::from(text.is_partial)]);
        }
        Ok(())
    }

    /// The new addresses of the pointers to the new texts of built-in modules.
    pub(crate) fn places_of_texts(&self, tables: &Tables) -> impl Iterator<Item = u64> {
        debug_assert_eq!(self.addresses.len(), tables.sections.len());
        let place = |text: &NewText| self.addresses[text.table] + (text.row + TEXT_IN_ROW) as u64;
        self.texts.iter().map(place)
    }

    /// Compares every part of the new file whose section `is_compared` names with the old one, byte by byte, apart from the
    /// addresses in it and from what [`Placement::write_builtins`] writes.
    pub(crate) fn check_bytes(
        &self,
        runtime: &impl Runtime,
        tables: &Tables,
        result: &impl Runtime,
        is_compared: impl Fn(&[u8]) -> bool,
    ) -> Result<(), Error> {
        let mut written: BTreeMap<usize, Vec<(usize, usize)>> = BTreeMap::new();
        if let Some(choice) = self.choice {
            for builtin in &choice.rules.builtins {
                let row = choice.rules.row_of(tables, builtin);
                written.entry(builtin.table).or_default().extend([
                    (row + LENGTH_IN_ROW, 4),
                    (row + TEXT_IN_ROW, 8),
                    (row + IS_PARTIAL_IN_ROW, 1),
                ]);
            }
        }
        for (index, section) in tables.sections.iter().enumerate() {
            let is_there = self.stays(index) || runtime.keeps_all_at(section.address);
            if !is_there || section.size == 0 || !is_compared(&tables.outputs[section.output as usize]) {
                continue;
            }
            let Some(old) = runtime.offset_of(section.address) else {
                continue;
            };
            let new_address = self.addresses[index];
            if !new_address.is_multiple_of(section.alignment) {
                return Err(Error::Damaged("a part of the new file is not aligned"));
            }
            let wrong = Error::OtherBytes(new_address);
            let size = section.size as usize;
            let new = result.offset_of(new_address).ok_or(Error::UnknownAddress(new_address))?;
            let old = runtime.data().get(old..old + size).ok_or(Error::NotAnExecutable)?;
            let new = result.data().get(new..new + size).ok_or(Error::NotAnExecutable)?;
            let mut fields = written.remove(&index).unwrap_or_default();
            let references = tables.references_of(index).iter();
            for reference in references.filter(|reference| reference.kind.width() > 0) {
                let at = reference.offset as usize;
                if reference.kind.is_in_instruction() {
                    let rest = |data| Ok(arm64::without_address(reference.kind, u32_at(data, at)?));
                    if rest(old)? != rest(new)? {
                        return Err(wrong);
                    }
                }
                fields.push((at, reference.kind.width()));
            }
            fields.sort_unstable();
            let mut start = 0;
            for (at, width) in fields.into_iter().chain([(size, 0)]) {
                if start < at && old[start..at] != new[start..at] {
                    return Err(wrong);
                }
                start = start.max(at + width);
            }
        }
        Ok(())
    }

    /// Follows each reference of `result`, the new file, by its own headers, as the kernel and the processor would.
    pub(crate) fn check(
        &self,
        runtime: &impl Runtime,
        tables: &Tables,
        result: &impl Runtime,
    ) -> Result<(), Error> {
        for (source, old_start) in self.sources(runtime, tables) {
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
                let before = led_to(runtime.data(), old_start, old_address)?;
                let actual = led_to(result.data(), new_start, new_address)?;
                let is_call = is_call(runtime, old_start, reference);
                let expected = match (reference.kind, self.aim(tables, source, reference, is_call))
                {
                    (ReferenceKind::Mark, _) => before,
                    (kind, _) if kind.is_to_unmoved() => before,
                    (ReferenceKind::Page21, Aim::Target) => {
                        let led_to = |start: u64| {
                            arm64::seen(
                                reference.kind,
                                start.wrapping_add_signed(reference.addend.into()),
                            )
                        };
                        if before != led_to(tables.sections[target].address) {
                            return Err(Error::MalformedTables);
                        }
                        led_to(self.addresses[target])
                    }
                    (kind, Aim::Stub(address)) if kind.is_in_instruction() => {
                        arm64::seen(kind, address)
                    }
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
                        address - distance_start(runtime)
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
fn is_call(runtime: &impl Runtime, start: usize, reference: &Reference) -> bool {
    if runtime.is_arm64() {
        return reference.kind == ReferenceKind::Branch26;
    }
    let before = |bytes: usize| {
        let at = (start + reference.offset as usize).checked_sub(bytes)?;
        runtime.data().get(at).copied()
    };
    let is_far_jump = before(2) == Some(0x0F) && before(1).is_some_and(|byte| byte & 0xF0 == 0x80);
    reference.kind == ReferenceKind::Relative32
        && (matches!(before(1), Some(0xE8 | 0xE9)) || is_far_jump)
}
