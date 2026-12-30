//! The headers of an ELF executable, as far as a cut reads and writes them.

use crate::Error;
use crate::placement::Runtime;

pub(crate) const PROGRAM_HEADER_BYTES: usize = 56;
pub(crate) const SECTION_HEADER_BYTES: usize = 64;
pub(crate) const LOAD: u32 = 1;
pub(crate) const NO_BITS: u32 = 8;
pub(crate) const STRING_TABLE: u32 = 3;
const X86_64: u16 = 62;
const ARM64: u16 = 183;
const EXECUTABLE: u32 = 1;
const WRITABLE: u32 = 2;
const IS_LOADED: u64 = 2;
/// No address and no size of a runtime comes near this, and sums of a few of them do not overflow.
pub(crate) const ADDRESS_LIMIT: u64 = 1 << 47;
/// The largest alignment of a section: so small that rounding up one section after another does not overflow either.
pub(crate) const ALIGNMENT_LIMIT: u64 = 1 << 30;

/// Whether `size` bytes from `start` on end at `limit` or in front of it.
pub(crate) fn is_within(start: u64, size: u64, limit: u64) -> bool {
    start <= limit && size <= limit - start
}

pub(crate) fn bytes_at<const N: usize>(data: &[u8], at: usize) -> Result<[u8; N], Error> {
    let end = at.checked_add(N).ok_or(Error::NotAnExecutable)?;
    data.get(at..end)
        .and_then(|bytes| bytes.try_into().ok())
        .ok_or(Error::NotAnExecutable)
}

pub(crate) fn u16_at(data: &[u8], at: usize) -> Result<u16, Error> {
    bytes_at(data, at).map(u16::from_le_bytes)
}

pub(crate) fn u32_at(data: &[u8], at: usize) -> Result<u32, Error> {
    bytes_at(data, at).map(u32::from_le_bytes)
}

pub(crate) fn u64_at(data: &[u8], at: usize) -> Result<u64, Error> {
    bytes_at(data, at).map(u64::from_le_bytes)
}

/// Writes `value` over what stands at `at`. Every place was read before with the functions above.
pub(crate) fn put<const N: usize>(data: &mut [u8], at: usize, value: [u8; N]) {
    data[at..at + N].copy_from_slice(&value);
}

#[derive(Debug, Clone)]
pub(crate) struct SectionHeader {
    pub(crate) name: Box<[u8]>,
    pub(crate) kind: u32,
    pub(crate) flags: u64,
    pub(crate) address: u64,
    pub(crate) offset: u64,
    pub(crate) size: u64,
    pub(crate) link: u32,
    pub(crate) info: u32,
    pub(crate) alignment: u64,
    pub(crate) entry_size: u64,
}

impl SectionHeader {
    pub(crate) fn is_loaded(&self) -> bool {
        self.flags & IS_LOADED != 0
    }

    pub(crate) fn has_bytes(&self) -> bool {
        self.kind != NO_BITS
    }

    pub(crate) fn contains(&self, address: u64) -> bool {
        address >= self.address && address - self.address < self.size
    }

    pub(crate) fn write(&self, name: u32, out: &mut Vec<u8>) {
        out.extend_from_slice(&name.to_le_bytes());
        out.extend_from_slice(&self.kind.to_le_bytes());
        for value in [self.flags, self.address, self.offset, self.size] {
            out.extend_from_slice(&value.to_le_bytes());
        }
        out.extend_from_slice(&self.link.to_le_bytes());
        out.extend_from_slice(&self.info.to_le_bytes());
        for value in [self.alignment, self.entry_size] {
            out.extend_from_slice(&value.to_le_bytes());
        }
    }
}

#[derive(Debug, Clone, Copy)]
pub(crate) struct ProgramHeader {
    /// Where the header itself stands in the file.
    pub(crate) at: usize,
    pub(crate) kind: u32,
    pub(crate) flags: u32,
    pub(crate) offset: u64,
    pub(crate) address: u64,
    pub(crate) file_size: u64,
    pub(crate) memory_size: u64,
}

impl ProgramHeader {
    pub(crate) fn is_code(&self) -> bool {
        self.kind == LOAD && self.flags & EXECUTABLE != 0
    }

    /// Whether the bytes of `section` are a part of those that this segment has in the file, at the same place by the
    /// address as by the offset.
    pub(crate) fn holds(&self, section: &SectionHeader) -> bool {
        section
            .address
            .checked_sub(self.address)
            .is_some_and(|inside| {
                is_within(inside, section.size, self.file_size)
                    && section.offset.checked_sub(self.offset) == Some(inside)
            })
    }

    pub(crate) fn is_writable(&self) -> bool {
        self.kind == LOAD && self.flags & WRITABLE != 0
    }

    pub(crate) fn is_read_only(&self) -> bool {
        self.kind == LOAD && self.flags & (WRITABLE | EXECUTABLE) == 0
    }

    pub(crate) fn write(&self, data: &mut [u8]) {
        for (field, value) in [
            (8, self.offset),
            (16, self.address),
            (24, self.address),
            (32, self.file_size),
            (40, self.memory_size),
        ] {
            put(data, self.at + field, value.to_le_bytes());
        }
    }
}

/// An executable for x86-64 or arm64 with its headers read. The bytes of its segments and of its loaded sections are inside the
/// file, and its addresses, sizes and alignments are below their limits.
pub(crate) struct Image<'a> {
    pub(crate) data: &'a [u8],
    pub(crate) is_arm64: bool,
    pub(crate) entry: u64,
    pub(crate) programs: Vec<ProgramHeader>,
    pub(crate) sections: Vec<SectionHeader>,
}

impl<'a> Image<'a> {
    pub(crate) fn read(data: &'a [u8]) -> Result<Self, Error> {
        let is_elf64 = data.starts_with(b"\x7fELF\x02\x01");
        if !is_elf64 || u16_at(data, 0x10)? != 2 {
            return Err(Error::NotAnExecutable);
        }
        let is_arm64 = match u16_at(data, 0x12)? {
            X86_64 => false,
            ARM64 => true,
            _ => return Err(Error::NotAnExecutable),
        };
        let place = |at: usize| -> Result<usize, Error> {
            usize::try_from(u64_at(data, at)?).map_err(|_| Error::NotAnExecutable)
        };
        let programs_at = place(0x20)?;
        let mut programs = Vec::new();
        for index in 0..usize::from(u16_at(data, 0x38)?) {
            let at = programs_at
                .checked_add(index * PROGRAM_HEADER_BYTES)
                .ok_or(Error::NotAnExecutable)?;
            programs.push(ProgramHeader {
                at,
                kind: u32_at(data, at)?,
                flags: u32_at(data, at + 4)?,
                offset: u64_at(data, at + 8)?,
                address: u64_at(data, at + 16)?,
                file_size: u64_at(data, at + 32)?,
                memory_size: u64_at(data, at + 40)?,
            });
        }
        let mut image = Self {
            data,
            is_arm64,
            entry: u64_at(data, 0x18)?,
            programs,
            sections: Vec::new(),
        };
        image.read_sections(place(0x28)?)?;
        image.validate()?;
        Ok(image)
    }

    /// The largest page that a kernel for this processor can have. Two segments with different rights never share one.
    pub(crate) fn page(&self) -> u64 {
        if self.is_arm64 { 0x1_0000 } else { 0x1000 }
    }

    fn validate(&self) -> Result<(), Error> {
        let length = self.data.len() as u64;
        for program in &self.programs {
            if !is_within(program.offset, program.file_size, length) {
                return Err(Error::Damaged("a segment is not inside the file"));
            }
            if !is_within(program.address, program.memory_size, ADDRESS_LIMIT) {
                return Err(Error::Damaged("a segment has no possible address"));
            }
        }
        for section in &self.sections {
            if !is_within(section.address, section.size, ADDRESS_LIMIT)
                || section.offset > ADDRESS_LIMIT
            {
                return Err(Error::Damaged("a section has no possible place"));
            }
            if !section.is_loaded() {
                continue;
            }
            if section.alignment > ALIGNMENT_LIMIT {
                return Err(Error::Damaged("a section has no possible alignment"));
            }
            if section.has_bytes() && !is_within(section.offset, section.size, length) {
                return Err(Error::Damaged("a section is not inside the file"));
            }
        }
        Ok(())
    }

    fn read_sections(&mut self, headers_at: usize) -> Result<(), Error> {
        let data = self.data;
        let count = usize::from(u16_at(data, 0x3C)?);
        let names_index = usize::from(u16_at(data, 0x3E)?);
        let mut names = Vec::with_capacity(count);
        for index in 0..count {
            let at = headers_at
                .checked_add(index * SECTION_HEADER_BYTES)
                .ok_or(Error::NotAnExecutable)?;
            names.push(u32_at(data, at)?);
            self.sections.push(SectionHeader {
                name: Box::default(),
                kind: u32_at(data, at + 4)?,
                flags: u64_at(data, at + 8)?,
                address: u64_at(data, at + 16)?,
                offset: u64_at(data, at + 24)?,
                size: u64_at(data, at + 32)?,
                link: u32_at(data, at + 40)?,
                info: u32_at(data, at + 44)?,
                alignment: u64_at(data, at + 48)?,
                entry_size: u64_at(data, at + 56)?,
            });
        }
        let table = self
            .sections
            .get(names_index)
            .cloned()
            .ok_or(Error::NotAnExecutable)?;
        let table = self.bytes_of(&table)?;
        for (section, name) in self.sections.iter_mut().zip(names) {
            let name = table.get(name as usize..).ok_or(Error::NotAnExecutable)?;
            let end = name.iter().take_while(|&&byte| byte != 0).count();
            section.name = name[..end].into();
        }
        Ok(())
    }

    pub(crate) fn section(&self, name: &[u8]) -> Option<&SectionHeader> {
        self.sections.iter().find(|section| *section.name == *name)
    }

    /// The bytes of a section in the file. A section without bytes has an empty slice.
    pub(crate) fn bytes_of(&self, section: &SectionHeader) -> Result<&'a [u8], Error> {
        if !section.has_bytes() {
            return Ok(&[]);
        }
        let start = usize::try_from(section.offset).map_err(|_| Error::NotAnExecutable)?;
        let size = usize::try_from(section.size).map_err(|_| Error::NotAnExecutable)?;
        start
            .checked_add(size)
            .and_then(|end| self.data.get(start..end))
            .ok_or(Error::NotAnExecutable)
    }

    /// Where the byte at `address` stands in the file, by the segments that the kernel loads.
    pub(crate) fn offset_of(&self, address: u64) -> Option<usize> {
        self.programs.iter().find_map(|program| {
            let inside = address.checked_sub(program.address)?;
            (program.kind == LOAD && inside < program.file_size)
                .then(|| usize::try_from(program.offset + inside).ok())
                .flatten()
        })
    }
}

impl Runtime for Image<'_> {
    fn is_arm64(&self) -> bool {
        self.is_arm64
    }

    fn data(&self) -> &[u8] {
        self.data
    }

    fn offset_of(&self, address: u64) -> Option<usize> {
        self.offset_of(address)
    }

    fn keeps_all_at(&self, address: u64) -> bool {
        let writable = self.programs.iter().find(|program| program.is_writable());
        writable.is_some_and(|writable| address >= writable.address)
    }
}
