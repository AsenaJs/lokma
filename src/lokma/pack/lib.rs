//! A compiled program as a file that unpacks itself: the starter of `starter/starter.c`, what the program loads, cut
//! into chunks that are compressed with zstd one by one, and a trailer of four numbers. Code goes through a filter for x86
//! calls first. The starter describes the layout.

#![forbid(unsafe_code)]

#[cfg(test)]
use bun_highway as _;

/// The last eight bytes of a packed file, `PACK_MARK` of the starter.
const MARK: u64 = 0x324b_5041_4d4b_4f4c;
const LEVEL: i32 = 22;
/// Each chunk of this many bytes is compressed on its own, so that the starter can decode them at the same time. Smaller
/// ones start faster and compress worse.
const CHUNK: usize = 1 << 20;
/// The most that is loaded of a program, `PACK_MOST` of the starter.
const MOST_BYTES: u32 = 1 << 31;
const MOST_HEADERS: usize = 128;
const HEADER: usize = 56;
const MOST_CHUNKS: usize = 4096;
const PAGE: u64 = 4096;

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Error {
    /// Not an executable of Linux for x86-64 that is linked for fixed addresses.
    NotAProgram,
    TooLarge,
    /// The segments, or the name of the dynamic linker, lie in a way that the starter cannot load.
    Layout,
    Compression,
}

impl Error {
    pub fn message(self) -> &'static str {
        match self {
            Error::NotAProgram => {
                "only an executable for Linux x64 with fixed addresses can be packed"
            }
            Error::TooLarge => {
                "a program of more than 2 GB, or with more parts than the starter takes, cannot be packed"
            }
            Error::Layout => {
                "the program cannot be packed: a segment overlaps another or is longer than its memory, or the name of the dynamic linker is not inside a segment"
            }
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

/// A segment that is loaded: where its bytes lie in the file, where they go, and whether they are code.
struct Segment {
    offset: usize,
    length: usize,
    address: u64,
    memory: u64,
    is_code: bool,
}

struct Program<'a> {
    headers: &'a [u8],
    segments: Vec<Segment>,
    entry: u64,
    /// Where the program headers lie once the program is loaded.
    headers_address: u64,
}

fn read_program(program: &[u8]) -> Option<Program<'_>> {
    const EXECUTABLE: u64 = 2;
    const X86_64: u64 = 62;
    const LOAD: u64 = 1;
    const CODE: u64 = 1;
    if !program.starts_with(b"\x7fELF\x02\x01")
        || number::<2>(program, 16)? != EXECUTABLE
        || number::<2>(program, 18)? != X86_64
        || number::<2>(program, 54)? != HEADER as u64
    {
        return None;
    }
    let table = usize::try_from(number::<8>(program, 32)?).ok()?;
    let count = usize::try_from(number::<2>(program, 56)?).ok()?;
    let headers = program.get(table..table.checked_add(count.checked_mul(HEADER)?)?)?;
    let mut segments = Vec::new();
    let mut headers_address = None;
    for header in headers.chunks_exact(HEADER) {
        if number::<4>(header, 0)? != LOAD {
            continue;
        }
        let offset = usize::try_from(number::<8>(header, 8)?).ok()?;
        let length = usize::try_from(number::<8>(header, 32)?).ok()?;
        program.get(offset..offset.checked_add(length)?)?;
        let address = number::<8>(header, 16)?;
        if offset <= table && table < offset + length {
            headers_address = Some(address.checked_add((table - offset) as u64)?);
        }
        segments.push(Segment {
            offset,
            length,
            address,
            memory: number::<8>(header, 40)?,
            is_code: number::<4>(header, 4)? & CODE != 0,
        });
    }
    Some(Program {
        headers,
        segments,
        entry: number::<8>(program, 24)?,
        headers_address: headers_address?,
    })
}

/// Whether two segments have a byte of memory in common.
fn share_bytes(one: &Segment, other: &Segment) -> bool {
    one.memory != 0
        && other.memory != 0
        && one.address < other.address.saturating_add(other.memory)
        && other.address < one.address.saturating_add(one.memory)
}

/// Refuses what the starter would load in another way than the kernel. It decodes the segments at the same time, so none
/// may have bytes of another, reserves one span of addresses for all of them, and reads the name of the dynamic linker
/// from memory, so it has to be among the bytes that are loaded.
fn check_layout(program: &Program) -> Result<(), Error> {
    const INTERPRETER: u64 = 3;
    let mut low = u64::MAX;
    let mut high = 0;
    for (index, segment) in program.segments.iter().enumerate() {
        let end = segment
            .address
            .checked_add(segment.memory)
            .and_then(|end| end.checked_next_multiple_of(PAGE))
            .ok_or(Error::TooLarge)?;
        low = low.min(segment.address - segment.address % PAGE);
        high = high.max(end);
        if segment.length as u64 > segment.memory
            || program.segments[..index]
                .iter()
                .any(|other| share_bytes(segment, other))
        {
            return Err(Error::Layout);
        }
    }
    if high.saturating_sub(low) > u64::from(MOST_BYTES) * 2 {
        return Err(Error::TooLarge);
    }
    for header in program.headers.chunks_exact(HEADER) {
        if number::<4>(header, 0) != Some(INTERPRETER) {
            continue;
        }
        let field = |at| number::<8>(header, at).ok_or(Error::NotAProgram);
        let (offset, address, length) = (field(8)?, field(16)?, field(32)?);
        let is_loaded = program.segments.iter().any(|segment| {
            offset
                .checked_sub(segment.offset as u64)
                .is_some_and(|within| {
                    address.checked_sub(segment.address) == Some(within)
                        && within
                            .checked_add(length)
                            .is_some_and(|end| end <= segment.length as u64)
                })
        });
        if !is_loaded {
            return Err(Error::Layout);
        }
    }
    Ok(())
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
    let read = read_program(program).ok_or(Error::NotAProgram)?;
    let loaded: u64 = read.segments.iter().map(|segment| segment.length as u64).sum();
    if loaded > u64::from(MOST_BYTES) || read.headers.len() > MOST_HEADERS * HEADER {
        return Err(Error::TooLarge);
    }
    check_layout(&read)?;
    let mut chunks = Vec::new();
    let mut frames = Vec::new();
    let mut count = 0;
    for segment in &read.segments {
        let bytes = &program[segment.offset..segment.offset + segment.length];
        for (index, chunk) in bytes.chunks(CHUNK).enumerate() {
            let at = segment.offset + index * CHUNK;
            let mut chunk = chunk.to_vec();
            if at == 0 {
                forget_sections(&mut chunk);
            }
            if segment.is_code {
                places_of_targets(&mut chunk);
            }
            let before = frames.len();
            bun_zstd::compress_append(&mut frames, &chunk, LEVEL).map_err(|_| Error::Compression)?;
            chunks.extend_from_slice(&(segment.address + (index * CHUNK) as u64).to_le_bytes());
            for value in [chunk.len(), frames.len() - before, usize::from(segment.is_code), 0] {
                chunks.extend_from_slice(&(value as u32).to_le_bytes());
            }
            count += 1;
        }
    }
    if count > MOST_CHUNKS {
        return Err(Error::TooLarge);
    }
    let mut packed = starter.to_vec();
    packed.extend_from_slice(&((read.headers.len() / HEADER) as u64).to_le_bytes());
    packed.extend_from_slice(read.headers);
    packed.extend_from_slice(&(count as u64).to_le_bytes());
    packed.extend_from_slice(&chunks);
    packed.extend_from_slice(&frames);
    let payload = (packed.len() - starter.len()) as u64;
    for value in [payload, read.entry, read.headers_address, MARK] {
        packed.extend_from_slice(&value.to_le_bytes());
    }
    Ok(packed)
}

#[cfg(test)]
mod tests {
    use super::*;

    const ADDRESS: u64 = 0x20_0000;

    /// An executable with one segment of code, which holds its headers and `code`, and `extra` behind it that is not
    /// loaded.
    fn program(code: &[u8], extra: &[u8]) -> Vec<u8> {
        let mut bytes = vec![0; 64 + HEADER];
        bytes[..6].copy_from_slice(b"\x7fELF\x02\x01");
        bytes[16] = 2;
        bytes[18] = 62;
        bytes[24..32].copy_from_slice(&(ADDRESS + 0x1000).to_le_bytes());
        bytes[32] = 64;
        bytes[54] = HEADER as u8;
        bytes[56] = 1;
        bytes[64] = 1;
        bytes[68] = 5;
        bytes[80..88].copy_from_slice(&ADDRESS.to_le_bytes());
        bytes.extend_from_slice(code);
        let loaded = bytes.len() as u64;
        bytes[64 + 32..64 + 40].copy_from_slice(&loaded.to_le_bytes());
        bytes[64 + 40..64 + 48].copy_from_slice(&loaded.to_le_bytes());
        bytes.extend_from_slice(extra);
        bytes
    }

    const LOADED: u32 = 1;
    const INTERPRETER: u32 = 3;

    /// A header of a program: `file` bytes at `offset` of the file that stand at `address` and take `memory` bytes there.
    struct Header {
        kind: u32,
        offset: u64,
        address: u64,
        file: u64,
        memory: u64,
    }

    fn loaded(offset: u64, address: u64, file: u64, memory: u64) -> Header {
        Header {
            kind: LOADED,
            offset,
            address,
            file,
            memory,
        }
    }

    /// An executable of 0x3000 bytes with these headers, the first of which has to hold them.
    fn program_of(headers: &[Header]) -> Vec<u8> {
        let mut bytes = program(&[0; 0x3000 - 64 - HEADER], b"");
        bytes[56] = headers.len() as u8;
        for (index, header) in headers.iter().enumerate() {
            let at = 64 + index * HEADER;
            bytes[at..at + HEADER].fill(0);
            bytes[at..at + 4].copy_from_slice(&header.kind.to_le_bytes());
            let fields = [
                (8, header.offset),
                (16, header.address),
                (32, header.file),
                (40, header.memory),
            ];
            for (field, value) in fields {
                bytes[at + field..at + field + 8].copy_from_slice(&value.to_le_bytes());
            }
        }
        bytes
    }

    fn packing(headers: &[Header]) -> Result<(), Error> {
        pack(&program_of(headers), b"starter").map(drop)
    }

    #[test]
    fn a_normal_layout_is_packed() {
        let interpreter = Header {
            kind: INTERPRETER,
            offset: 0x800,
            address: ADDRESS + 0x800,
            file: 28,
            memory: 28,
        };
        assert_eq!(
            packing(&[
                loaded(0, ADDRESS, 0x1000, 0x1000),
                interpreter,
                loaded(0x2000, ADDRESS + 0x20_0000, 0x1000, 0x8000),
                loaded(0x1000, ADDRESS + 0x1000, 0x800, 0x800),
                loaded(0x1800, ADDRESS + 0x1800, 0x800, 0x800),
                loaded(0, ADDRESS + 0x1400, 0, 0),
            ]),
            Ok(())
        );
    }

    #[test]
    fn segments_that_share_bytes_are_refused() {
        let first = || loaded(0, ADDRESS, 0x1000, 0x1000);
        for other in [
            loaded(0x1000, ADDRESS + 0xfff, 0x100, 0x100),
            loaded(0x1000, ADDRESS + 0x100, 0x100, 0x100),
            loaded(0x1000, ADDRESS - 0x1000, 0x100, 0x3000),
        ] {
            assert_eq!(packing(&[first(), other]), Err(Error::Layout));
        }
        assert_eq!(
            packing(&[first(), loaded(0x1000, ADDRESS + 0x2000, 0x200, 0x100)]),
            Err(Error::Layout)
        );
    }

    #[test]
    fn addresses_too_far_apart_are_refused() {
        let first = || loaded(0, ADDRESS, 0x1000, 0x1000);
        let most = u64::from(MOST_BYTES) * 2;
        assert_eq!(
            packing(&[
                first(),
                loaded(0x1000, ADDRESS + most - 0x1000, 0x100, 0x1000)
            ]),
            Ok(())
        );
        for other in [
            loaded(0x1000, ADDRESS + most - 0x1000, 0x100, 0x1001),
            loaded(0x1000, ADDRESS + most, 0x100, 0x100),
            loaded(0x1000, ADDRESS + 0x1000, 0x100, most),
            loaded(0x1000, ADDRESS + 0x1000, 0x100, u64::MAX),
            loaded(0x1000, u64::MAX - 0x200, 0x100, 0x100),
        ] {
            assert_eq!(packing(&[first(), other]), Err(Error::TooLarge));
        }
    }

    #[test]
    fn the_name_of_the_linker_has_to_be_loaded() {
        for (offset, address, length) in [
            (0x1800, ADDRESS + 0x1800, 28),
            (0x800, ADDRESS + 0x900, 28),
            (0xff0, ADDRESS + 0xff0, 28),
            (0x800, ADDRESS - 0x800, 28),
            (0x800, ADDRESS + 0x800, u64::MAX),
        ] {
            let interpreter = Header {
                kind: INTERPRETER,
                offset,
                address,
                file: length,
                memory: length,
            };
            assert_eq!(
                packing(&[loaded(0, ADDRESS, 0x1000, 0x2000), interpreter]),
                Err(Error::Layout),
                "{offset:#x} {address:#x}"
            );
        }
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
    fn the_largest_chunk_and_more_have_a_way_back() {
        for size in [CHUNK as u32, MOST_BYTES] {
            for operand in [1, 0x1234, size / 2, size - 10_000, size - 5] {
                for near in [0, size - operand, size, operand.wrapping_neg(), u32::MAX - operand] {
                    for step in -2_000..2_000 {
                        let distance = near.wrapping_add_signed(step);
                        let value = place_of_target(distance, operand, size);
                        assert_eq!(distance_of(value, operand, size), distance, "{operand} {distance}");
                    }
                }
            }
        }
    }

    #[test]
    fn only_what_is_loaded_is_taken() {
        let read = program(b"", b"symbols");
        let read = read_program(&read).unwrap();
        assert_eq!(read.segments[0].length, 120);
        assert_eq!((read.entry, read.headers_address), (ADDRESS + 0x1000, ADDRESS + 64));
        assert!(read_program(b"#!/bin/sh\n").is_none());
        let mut other = program(b"", b"");
        other[18] = 183;
        assert!(read_program(&other).is_none());
    }

    #[test]
    fn each_chunk_is_a_frame_for_its_address() {
        let code: Vec<u8> = (0..CHUNK * 5 / 2).map(|at| (at % 251) as u8).collect();
        let plain = program(&code, b"not loaded");
        let packed = pack(&plain, b"starter").unwrap();
        let trailer = &packed[packed.len() - 32..];
        assert_eq!(number::<8>(trailer, 0), Some((packed.len() - 7 - 32) as u64));
        assert_eq!(number::<8>(trailer, 8), Some(ADDRESS + 0x1000));
        assert_eq!(number::<8>(trailer, 16), Some(ADDRESS + 64));
        assert_eq!(number::<8>(trailer, 24), Some(MARK));
        let payload = &packed[7..];
        assert_eq!(number::<8>(payload, 0), Some(1));
        let table = 8 + HEADER;
        assert_eq!(number::<8>(payload, table), Some(3));
        let mut frame = table + 8 + 3 * 24;
        let mut unpacked = Vec::new();
        for index in 0..3 {
            let entry = table + 8 + index * 24;
            assert_eq!(number::<8>(payload, entry), Some(ADDRESS + (index * CHUNK) as u64));
            let length = number::<4>(payload, entry + 12).unwrap() as usize;
            assert_eq!(number::<4>(payload, entry + 16), Some(1));
            let mut chunk = bun_zstd::decompress_alloc(&payload[frame..frame + length]).unwrap();
            assert_eq!(number::<4>(payload, entry + 8), Some(chunk.len() as u64));
            distances_back(&mut chunk);
            unpacked.extend_from_slice(&chunk);
            frame += length;
        }
        assert_eq!(frame + 32, payload.len());
        let mut expected = plain[..120 + code.len()].to_vec();
        forget_sections(&mut expected);
        assert_eq!(unpacked, expected);
    }
}
