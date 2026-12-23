//! A compiled program as a file that unpacks itself: the starter of `starter/starter.c`, the loaded part of the program
//! behind a filter for x86 calls and compressed with zstd, and a trailer of four numbers.

#![forbid(unsafe_code)]

#[cfg(test)]
use bun_highway as _;

/// The last eight bytes of a packed file, `PACK_MARK` of the starter.
const MARK: u64 = 0x314b_5041_4d4b_4f4c;
const LEVEL: i32 = 22;
/// The most that is loaded of a program, `PACK_MOST` of the starter. In a larger one a distance that `place_of_target`
/// moves out of the way could look like a place.
const MOST_BYTES: u32 = 1 << 31;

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
            Error::TooLarge => "a program of more than 2 GB cannot be packed",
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

/// What stands at `operand` in a file of `size` bytes instead of `distance`.
fn place_of_target(distance: u32, operand: u32, size: u32) -> u32 {
    let target = distance.wrapping_add(operand);
    if target < size {
        target
    } else if distance < size {
        distance.wrapping_sub(size)
    } else {
        distance
    }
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
        let distance = u32::from_le_bytes([bytes[0], bytes[1], bytes[2], bytes[3]]);
        let value = place_of_target(distance, operand as u32, size);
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
    if length > MOST_BYTES as usize {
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

    fn distance_of(value: u32, operand: u32, size: u32) -> u32 {
        if value < size {
            value.wrapping_sub(operand)
        } else if value >= operand.wrapping_neg() {
            value.wrapping_add(size)
        } else {
            value
        }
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
            let value = u32::from_be_bytes(data[operand..operand + 4].try_into().unwrap());
            let value = distance_of(value, operand as u32, size);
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
    fn the_largest_program_has_a_way_back() {
        let size = MOST_BYTES;
        for operand in [1, 0x1234_5678, size / 2, size - 1_000_000, size - 5] {
            for near in [0, size - operand, size, operand.wrapping_neg(), u32::MAX - operand] {
                for step in -2_000..2_000 {
                    let distance = near.wrapping_add_signed(step);
                    let value = place_of_target(distance, operand, size);
                    assert_eq!(distance_of(value, operand, size), distance, "{operand} {distance}");
                }
            }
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
