//! A compiled program as a file that unpacks itself: the starter of `starter/starter.c`, the loaded part of the program
//! behind a filter for x86 calls and compressed with zstd, and a trailer of four numbers.

#![forbid(unsafe_code)]

#[cfg(test)]
use bun_highway as _;

/// The last eight bytes of a packed file, `PACK_MARK` of the starter.
const MARK: u64 = 0x314b_5041_4d4b_4f4c;
const LEVEL: i32 = 22;

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Error {
    /// Not an executable of Linux for x86-64 that is linked for fixed addresses.
    NotAProgram,
    TooLarge,
    Compression,
}

impl Error {
    pub fn message(self) -> &'static str {
        match self {
            Error::NotAProgram => {
                "only an executable for Linux x64 with fixed addresses can be packed"
            }
            Error::TooLarge => "a program of 4 GB or more cannot be packed",
            Error::Compression => "the program cannot be compressed",
        }
    }
}

fn number<const N: usize>(bytes: &[u8], at: usize) -> Option<u64> {
    let mut value = [0; 8];
    value
        .get_mut(..N)?
        .copy_from_slice(bytes.get(at..at.checked_add(N)?)?);
    Some(u64::from_le_bytes(value))
}

/// Where the last byte of a segment that is loaded ends in the file. What follows, such as symbols, is not needed to run.
fn loaded_length(program: &[u8]) -> Option<usize> {
    const EXECUTABLE: u64 = 2;
    const X86_64: u64 = 62;
    const LOAD: u64 = 1;
    if !program.starts_with(b"\x7fELF\x02\x01")
        || number::<2>(program, 16)? != EXECUTABLE
        || number::<2>(program, 18)? != X86_64
    {
        return None;
    }
    let table = usize::try_from(number::<8>(program, 32)?).ok()?;
    let entry = usize::try_from(number::<2>(program, 54)?).ok()?;
    let count = usize::try_from(number::<2>(program, 56)?).ok()?;
    let mut end = 0;
    for index in 0..count {
        let header = table.checked_add(index.checked_mul(entry)?)?;
        if number::<4>(program, header)? != LOAD {
            continue;
        }
        let offset = number::<8>(program, header.checked_add(8)?)?;
        let length = number::<8>(program, header.checked_add(32)?)?;
        end = end.max(offset.checked_add(length)?);
    }
    usize::try_from(end)
        .ok()
        .filter(|&end| end != 0 && end <= program.len())
}

/// The target of each near call and jump (`E8`, `E9`, `0F 8x`) as a place in the file instead of a distance, so that the
/// calls of one function are the same bytes. Only a target inside the file is changed, and what a distance would be
/// mistaken for afterwards. `distances_back` of the starter is the other direction.
fn places_of_targets(data: &mut [u8]) {
    let size = data.len() as u32;
    let mut at = 0;
    while at + 6 < data.len() {
        let skip = match (data[at], data[at + 1]) {
            (0xe8 | 0xe9, _) => 1,
            (0x0f, second) if second & 0xf0 == 0x80 => 2,
            _ => {
                at += 1;
                continue;
            }
        };
        let operand = at + skip;
        let Some(bytes) = data.get_mut(operand..operand + 4) else {
            break;
        };
        let mut value = u32::from_le_bytes([bytes[0], bytes[1], bytes[2], bytes[3]]);
        let target = value.wrapping_add(operand as u32);
        if target < size {
            value = target;
        } else if value < size {
            value = value.wrapping_sub(size);
        }
        bytes.copy_from_slice(&value.to_be_bytes());
        at = operand + 4;
    }
}

/// The section headers are not loaded, so they are not in the packed file.
fn forget_sections(program: &mut [u8]) {
    for range in [40..48, 60..62, 62..64] {
        if let Some(bytes) = program.get_mut(range) {
            bytes.fill(0);
        }
    }
}

/// The packed file of `program`.
pub fn pack(program: &[u8], starter: &[u8]) -> Result<Vec<u8>, Error> {
    let length = loaded_length(program).ok_or(Error::NotAProgram)?;
    if u32::try_from(length).is_err() {
        return Err(Error::TooLarge);
    }
    let mut loaded = program[..length].to_vec();
    forget_sections(&mut loaded);
    places_of_targets(&mut loaded);
    let mut packed = starter.to_vec();
    bun_zstd::compress_append(&mut packed, &loaded, LEVEL).map_err(|_| Error::Compression)?;
    let compressed = (packed.len() - starter.len()) as u64;
    for value in [compressed, length as u64, 0, MARK] {
        packed.extend_from_slice(&value.to_le_bytes());
    }
    Ok(packed)
}

#[cfg(test)]
mod tests {
    use super::*;

    fn program(extra: &[u8]) -> Vec<u8> {
        let mut bytes = vec![0; 64 + 56];
        bytes[..6].copy_from_slice(b"\x7fELF\x02\x01");
        bytes[16] = 2;
        bytes[18] = 62;
        bytes[32] = 64;
        bytes[54] = 56;
        bytes[56] = 1;
        bytes[64] = 1;
        let loaded = bytes.len() as u64;
        bytes[64 + 32..64 + 40].copy_from_slice(&loaded.to_le_bytes());
        bytes.extend_from_slice(extra);
        bytes
    }

    fn distances_back(data: &mut [u8]) {
        let size = data.len() as u32;
        let mut at = 0;
        while at + 6 < data.len() {
            let skip = match (data[at], data[at + 1]) {
                (0xe8 | 0xe9, _) => 1,
                (0x0f, second) if second & 0xf0 == 0x80 => 2,
                _ => {
                    at += 1;
                    continue;
                }
            };
            let operand = at + skip;
            let mut value = u32::from_be_bytes(data[operand..operand + 4].try_into().unwrap());
            if value < size {
                value = value.wrapping_sub(operand as u32);
            } else if value >= (operand as u32).wrapping_neg() {
                value = value.wrapping_add(size);
            }
            data[operand..operand + 4].copy_from_slice(&value.to_le_bytes());
            at = operand + 4;
        }
    }

    #[test]
    fn the_filter_has_a_way_back() {
        let mut seed = 0x2545_f491_4f6c_dd1du64;
        for length in [0, 5, 6, 7, 64, 4096, 100_000] {
            let data: Vec<u8> = (0..length)
                .map(|_| {
                    seed ^= seed << 13;
                    seed ^= seed >> 7;
                    seed ^= seed << 17;
                    [0xe8, 0xe9, 0x0f, 0x85, 0, 0xff, seed as u8, (seed >> 8) as u8]
                        [(seed >> 16) as usize % 8]
                })
                .collect();
            let mut changed = data.clone();
            places_of_targets(&mut changed);
            distances_back(&mut changed);
            assert_eq!(changed, data, "{length}");
        }
    }

    #[test]
    fn only_the_loaded_part_is_taken() {
        assert_eq!(loaded_length(&program(b"symbols")), Some(120));
        assert_eq!(loaded_length(b"#!/bin/sh\n"), None);
        let mut other = program(b"");
        other[18] = 183;
        assert_eq!(loaded_length(&other), None);
    }

    #[test]
    fn a_packed_file_ends_with_its_trailer() {
        let packed = pack(&program(&[0; 100]), b"starter").unwrap();
        assert!(packed.starts_with(b"starter\x28\xb5\x2f\xfd"));
        let end = &packed[packed.len() - 32..];
        assert_eq!(number::<8>(end, 0), Some((packed.len() - 7 - 32) as u64));
        assert_eq!(number::<8>(end, 8), Some(120));
        assert_eq!(number::<8>(end, 24), Some(MARK));
    }
}
